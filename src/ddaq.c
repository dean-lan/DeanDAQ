/*
 * Copyright (c) 2026, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-08-22     dean-lan     first version
 */

#include <rtdbg.h>
#include <rtdevice.h>
#include "ddaq.h"
#include "ddaq_topics.h"

#ifndef DDAQ_MAX_SUBSCRIBERS
#define DDAQ_MAX_SUBSCRIBERS      8
#endif
#ifndef DDAQ_MAX_QUEUE_DEPTH
#define DDAQ_MAX_QUEUE_DEPTH      8
#endif

/* ===================== Size-segregated block pools (lwIP-pbuf-like) =====================
 * Three static pools with Kconfig-tunable sizes/counts. Blocks are header + payload,
 * payload capacity = pool size. Allocation is ISR-safe (no malloc). */
struct ddaq_block_slot
{
    rt_uint16_t ref;        /* reference count */
    rt_uint16_t flags;      /* bit0: committed (in ring) */
    rt_uint8_t pool_id;     /* owning pool index */
    rt_size_t len;          /* actual payload length */
};

#define DDAQ_SLOT_HDR_SIZE        (sizeof(struct ddaq_block_slot))
#define DDAQ_SLOT_SIZE(psz)       (DDAQ_SLOT_HDR_SIZE + (psz))
#define DDAQ_PAYLOAD(slot)        ((rt_uint8_t *)(slot) + DDAQ_SLOT_HDR_SIZE)
#define DDAQ_FLAG_IN_RING         (1 << 0)

#define DDAQ_ARRAY_N(n)           ((n) > 0 ? (n) : 1)

struct ddaq_pool
{
    rt_size_t blk_size;     /* payload capacity */
    rt_size_t count;        /* number of blocks */
    rt_uint8_t *arena;      /* slots */
    rt_uint8_t *used;       /* used bitmap */
};

static rt_uint8_t ddaq_pool0_arena[DDAQ_ARRAY_N(DDAQ_POOL0_COUNT) * DDAQ_SLOT_SIZE(DDAQ_POOL0_SIZE)];
static rt_uint8_t ddaq_pool0_used[DDAQ_ARRAY_N(DDAQ_POOL0_COUNT)];
static rt_uint8_t ddaq_pool1_arena[DDAQ_ARRAY_N(DDAQ_POOL1_COUNT) * DDAQ_SLOT_SIZE(DDAQ_POOL1_SIZE)];
static rt_uint8_t ddaq_pool1_used[DDAQ_ARRAY_N(DDAQ_POOL1_COUNT)];
static rt_uint8_t ddaq_pool2_arena[DDAQ_ARRAY_N(DDAQ_POOL2_COUNT) * DDAQ_SLOT_SIZE(DDAQ_POOL2_SIZE)];
static rt_uint8_t ddaq_pool2_used[DDAQ_ARRAY_N(DDAQ_POOL2_COUNT)];

static struct ddaq_pool ddaq_pools[3] =
{
    { DDAQ_POOL0_SIZE, DDAQ_POOL0_COUNT, ddaq_pool0_arena, ddaq_pool0_used },
    { DDAQ_POOL1_SIZE, DDAQ_POOL1_COUNT, ddaq_pool1_arena, ddaq_pool1_used },
    { DDAQ_POOL2_SIZE, DDAQ_POOL2_COUNT, ddaq_pool2_arena, ddaq_pool2_used },
};
#define DDAQ_POOL_NUM     (sizeof(ddaq_pools) / sizeof(ddaq_pools[0]))

static struct ddaq_block_slot *ddaq_pool_alloc(rt_size_t len)
{
    rt_size_t p, i;

    for (p = 0; p < DDAQ_POOL_NUM; p++)
    {
        if (ddaq_pools[p].count == 0 || ddaq_pools[p].blk_size < len)
        {
            continue;
        }
        for (i = 0; i < ddaq_pools[p].count; i++)
        {
            if (!ddaq_pools[p].used[i])
            {
                struct ddaq_block_slot *slot;

                ddaq_pools[p].used[i] = 1;
                slot = (struct ddaq_block_slot *)(ddaq_pools[p].arena + i * DDAQ_SLOT_SIZE(ddaq_pools[p].blk_size));
                rt_memset(slot, 0, DDAQ_SLOT_HDR_SIZE);
                slot->pool_id = (rt_uint8_t)p;
                return slot;
            }
        }
    }
    return RT_NULL;
}

static void ddaq_pool_free(struct ddaq_block_slot *slot)
{
    struct ddaq_pool *pool;
    rt_size_t i;

    if (slot == RT_NULL)
    {
        return;
    }
    pool = &ddaq_pools[slot->pool_id];
    i = ((rt_uint8_t *)slot - pool->arena) / DDAQ_SLOT_SIZE(pool->blk_size);
    pool->used[i] = 0;
}

/* Drop one reference; recycle the block when it is no longer referenced and no longer
 * committed in a topic ring. */
static void ddaq_slot_ref_dec(struct ddaq_block_slot *slot)
{
    if (slot->ref > 0)
    {
        slot->ref--;
    }
    if (slot->ref == 0 && !(slot->flags & DDAQ_FLAG_IN_RING))
    {
        ddaq_pool_free(slot);
    }
}

/* ===================== Topic rings ===================== */
struct ddaq_ring_entry
{
    struct ddaq_block_slot *slot;
    rt_uint32_t seq;                /* monotonically increasing per topic */
};

struct ddaq_topic
{
    rt_uint16_t head;               /* next write index */
    rt_uint16_t occupied;           /* committed entries */
    rt_uint32_t pub_seq;
    struct ddaq_ring_entry ring[DDAQ_MAX_QUEUE_DEPTH];
};

static struct ddaq_topic ddaq_topics_state[DDAQ_TOPIC_COUNT];

/* ===================== Subscribers ===================== */
struct ddaq_subscriber
{
    rt_bool_t used;
    rt_uint16_t topic_id;
    rt_uint16_t mode;
    struct ddaq_block_slot *cur;      /* LATEST: current block (reference held) */
    rt_uint16_t ring_idx;           /* QUEUE: next ring index to consume */
    rt_uint32_t consumed_seq;       /* QUEUE: sequence watermark */
    rt_uint32_t notif_seq;          /* LATEST: last published seq this sub was notified of */
    struct rt_semaphore sem;
    void (*callback)(void *arg);
    void *arg;
};

static struct ddaq_subscriber ddaq_subs[DDAQ_MAX_SUBSCRIBERS];

/* Single global lock for the pool/ring/subscriber shared state. In single-core
 * builds rt_spin_lock_irqsave() degrades to interrupt disabling (no behavioural
 * change); under RT_USING_SMP it provides real cross-core mutual exclusion plus
 * local interrupt masking, which plain rt_hw_interrupt_disable() cannot. */
RT_DEFINE_SPINLOCK(ddaq_lock);

/* ===================== Topic registry ===================== */
rt_uint16_t ddaq_topic_find(const char *name)
{
    rt_uint16_t i;

    for (i = 0; i < DDAQ_TOPIC_COUNT; i++)
    {
        if (rt_strcmp(ddaq_topics[i].name, name) == 0)
        {
            return i;
        }
    }
    return DDAQ_TOPIC_INVALID;
}

/* ===================== Publish ===================== */
rt_err_t ddaq_publish(rt_uint16_t id, const void *data, rt_size_t len)
{
    struct ddaq_topic *tp;
    struct ddaq_block_slot *slot;
    rt_int32_t notify[DDAQ_MAX_SUBSCRIBERS];
    rt_int32_t nnotify = 0;
    rt_base_t level;
    int i;

    if (id >= DDAQ_TOPIC_COUNT)
    {
        return -RT_EINVAL;
    }
    if (data == RT_NULL || len == 0 || len > ddaq_topics[id].max_size)
    {
        return -RT_EINVAL;
    }

    /* Allocate a pooled block (ISR-safe). The pool/ring shared state must be
     * updated atomically, so it is guarded by a short critical section
     * (spinlock + irqsave; plain interrupt disable alone would not protect
     * against other cores under RT_USING_SMP). */
    level = rt_spin_lock_irqsave(&ddaq_lock);
    slot = ddaq_pool_alloc(len);
    if (slot == RT_NULL)
    {
        /* Backpressure: evict the oldest committed block with no outstanding
         * references, then retry. */
        tp = &ddaq_topics_state[id];
        for (i = 0; i < (int)tp->occupied; i++)
        {
            rt_uint16_t idx = (rt_uint16_t)((tp->head + DDAQ_MAX_QUEUE_DEPTH - tp->occupied + i) % DDAQ_MAX_QUEUE_DEPTH);
            struct ddaq_ring_entry *old = &tp->ring[idx];
            if (old->slot != RT_NULL && old->slot->ref == 0)
            {
                old->slot->flags &= ~DDAQ_FLAG_IN_RING;
                ddaq_pool_free(old->slot);
                old->slot = RT_NULL;
                tp->occupied--;
                break;
            }
        }
        slot = ddaq_pool_alloc(len);
    }
    rt_spin_unlock_irqrestore(&ddaq_lock, level);
    if (slot == RT_NULL)
    {
        LOG_W("ddaq: pool exhausted, publish dropped (topic %u)", id);
        return -RT_EFULL;
    }

    /* The block is still private to this publisher: safe to fill without the lock. */
    rt_memcpy(DDAQ_PAYLOAD(slot), data, len);
    slot->len = len;

    /* Commit to the topic ring and refresh LATEST subscribers' references. */
    level = rt_spin_lock_irqsave(&ddaq_lock);
    tp = &ddaq_topics_state[id];

    /* Ring full: evict the oldest committed entry (kept alive by any outstanding
     * references, recycled when they drop to 0). */
    if (tp->occupied >= ddaq_topics[id].queue_depth)
    {
        rt_uint16_t idx = (rt_uint16_t)((tp->head + DDAQ_MAX_QUEUE_DEPTH - tp->occupied) % DDAQ_MAX_QUEUE_DEPTH);
        struct ddaq_ring_entry *old = &tp->ring[idx];
        if (old->slot != RT_NULL)
        {
            old->slot->flags &= ~DDAQ_FLAG_IN_RING;
            if (old->slot->ref == 0)
            {
                ddaq_pool_free(old->slot);
            }
            old->slot = RT_NULL;
        }
        tp->occupied--;
    }

    tp->ring[tp->head].slot = slot;
    tp->ring[tp->head].seq = ++tp->pub_seq;
    slot->flags |= DDAQ_FLAG_IN_RING;
    tp->head = (rt_uint16_t)((tp->head + 1) % DDAQ_MAX_QUEUE_DEPTH);
    tp->occupied++;

    for (i = 0; i < DDAQ_MAX_SUBSCRIBERS; i++)
    {
        struct ddaq_subscriber *sub = &ddaq_subs[i];

        if (!sub->used || sub->topic_id != id)
        {
            continue;
        }
        if (sub->mode == DDAQ_MODE_LATEST)
        {
            if (sub->cur != RT_NULL)
            {
                ddaq_slot_ref_dec(sub->cur);
            }
            sub->cur = slot;
            slot->ref++;
            /* LATEST: notify only when this subscriber has not been notified of
             * the current message yet; otherwise a slow consumer is woken up once
             * per publish but keeps reading the same latest block (wakeup storm). */
            if (sub->notif_seq < tp->pub_seq)
            {
                sub->notif_seq = tp->pub_seq;
                notify[nnotify++] = i;
            }
        }
        else
        {
            notify[nnotify++] = i;   /* QUEUE: notify on every committed message */
        }
    }
    rt_spin_unlock_irqrestore(&ddaq_lock, level);

    /* Notify outside the critical section: rt_sem_release() may reschedule. */
    for (i = 0; i < nnotify; i++)
    {
        struct ddaq_subscriber *sub = &ddaq_subs[notify[i]];

        rt_sem_release(&sub->sem);
        if (sub->callback != RT_NULL)
        {
            sub->callback(sub->arg);
        }
    }

    return RT_EOK;
}

/* ===================== Subscribe ===================== */
rt_int32_t ddaq_subscribe(rt_uint16_t id, enum ddaq_sub_mode mode)
{
    int i;

    if (id >= DDAQ_TOPIC_COUNT)
    {
        return DDAQ_HANDLE_INVALID;
    }

    for (i = 0; i < DDAQ_MAX_SUBSCRIBERS; i++)
    {
        struct ddaq_subscriber *sub = &ddaq_subs[i];

        if (!sub->used)
        {
            rt_sem_init(&sub->sem, "ddaq", 0, RT_IPC_FLAG_FIFO);
            sub->topic_id = id;
            sub->mode = (rt_uint16_t)mode;
            sub->cur = RT_NULL;
            sub->ring_idx = 0;
            sub->consumed_seq = 0;
            sub->notif_seq = 0;
            sub->callback = RT_NULL;
            sub->arg = RT_NULL;
            sub->used = RT_TRUE;
            return i;
        }
    }

    LOG_E("ddaq: no free subscriber slot (DDAQ_MAX_SUBSCRIBERS=%d)", DDAQ_MAX_SUBSCRIBERS);
    return DDAQ_HANDLE_INVALID;
}

rt_err_t ddaq_unsubscribe(rt_int32_t handle)
{
    struct ddaq_subscriber *sub;
    rt_base_t level;

    if (handle < 0 || handle >= DDAQ_MAX_SUBSCRIBERS)
    {
        return -RT_EINVAL;
    }
    sub = &ddaq_subs[handle];
    if (!sub->used)
    {
        return -RT_EINVAL;
    }

    level = rt_spin_lock_irqsave(&ddaq_lock);
    if (sub->cur != RT_NULL)
    {
        ddaq_slot_ref_dec(sub->cur);
        sub->cur = RT_NULL;
    }
    rt_spin_unlock_irqrestore(&ddaq_lock, level);
    rt_sem_detach(&sub->sem);
    sub->used = RT_FALSE;
    return RT_EOK;
}

rt_err_t ddaq_wait(rt_int32_t handle, rt_int32_t timeout)
{
    struct ddaq_subscriber *sub;

    if (handle < 0 || handle >= DDAQ_MAX_SUBSCRIBERS)
    {
        return -RT_EINVAL;
    }
    sub = &ddaq_subs[handle];
    if (!sub->used)
    {
        return -RT_EINVAL;
    }

    return rt_sem_take(&sub->sem, timeout);
}

/* ===================== Zero-copy read ===================== */
rt_err_t ddaq_borrow(rt_int32_t handle, struct ddaq_block *blk)
{
    struct ddaq_subscriber *sub;
    struct ddaq_block_slot *slot;
    rt_base_t level;

    if (handle < 0 || handle >= DDAQ_MAX_SUBSCRIBERS || blk == RT_NULL)
    {
        return -RT_EINVAL;
    }
    sub = &ddaq_subs[handle];
    if (!sub->used)
    {
        return -RT_EINVAL;
    }

    if (sub->mode == DDAQ_MODE_LATEST)
    {
        level = rt_spin_lock_irqsave(&ddaq_lock);
        slot = sub->cur;
        if (slot != RT_NULL)
        {
            slot->ref++;            /* borrow reference; keeps it alive until release */
        }
        rt_spin_unlock_irqrestore(&ddaq_lock, level);
        if (slot == RT_NULL)
        {
            return -RT_EEMPTY;      /* no message published yet */
        }
    }
    else
    {
        struct ddaq_topic *tp = &ddaq_topics_state[sub->topic_id];
        struct ddaq_ring_entry *e;

        level = rt_spin_lock_irqsave(&ddaq_lock);
        e = &tp->ring[sub->ring_idx];
        if (e->slot == RT_NULL || e->seq <= sub->consumed_seq)
        {
            rt_spin_unlock_irqrestore(&ddaq_lock, level);
            return -RT_EEMPTY;      /* nothing new to consume */
        }
        slot = e->slot;
        sub->consumed_seq = e->seq;
        sub->ring_idx = (rt_uint16_t)((sub->ring_idx + 1) % DDAQ_MAX_QUEUE_DEPTH);
        slot->ref++;
        rt_spin_unlock_irqrestore(&ddaq_lock, level);
    }

    blk->data = DDAQ_PAYLOAD(slot);
    blk->len = slot->len;
    return RT_EOK;
}

rt_err_t ddaq_release(rt_int32_t handle, struct ddaq_block *blk)
{
    struct ddaq_block_slot *slot;
    rt_base_t level;

    RT_UNUSED(handle);
    if (blk == RT_NULL || blk->data == RT_NULL)
    {
        return -RT_EINVAL;
    }

    slot = (struct ddaq_block_slot *)((rt_uint8_t *)blk->data - DDAQ_SLOT_HDR_SIZE);
    level = rt_spin_lock_irqsave(&ddaq_lock);
    ddaq_slot_ref_dec(slot);
    rt_spin_unlock_irqrestore(&ddaq_lock, level);
    blk->data = RT_NULL;
    blk->len = 0;
    return RT_EOK;
}

rt_err_t ddaq_copy(rt_int32_t handle, void *dst, rt_size_t size)
{
    struct ddaq_block blk;
    rt_size_t n;
    rt_err_t ret;

    ret = ddaq_borrow(handle, &blk);
    if (ret != RT_EOK)
    {
        return ret;
    }
    n = (blk.len < size) ? blk.len : size;
    rt_memcpy(dst, blk.data, n);
    ddaq_release(handle, &blk);
    return RT_EOK;
}

rt_err_t ddaq_set_update_callback(rt_int32_t handle, void (*callback)(void *arg), void *arg)
{
    struct ddaq_subscriber *sub;

    if (handle < 0 || handle >= DDAQ_MAX_SUBSCRIBERS)
    {
        return -RT_EINVAL;
    }
    sub = &ddaq_subs[handle];
    if (!sub->used)
    {
        return -RT_EINVAL;
    }

    sub->callback = callback;
    sub->arg = arg;
    return RT_EOK;
}
