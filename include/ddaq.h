/*
 * Copyright (c) 2026, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-08-22     dean-lan     first version
 */

/**
 * @file ddaq.h
 * @brief DDAQ (DeanDAQ) lightweight publish/subscribe data-acquisition bus for RT-Thread
 *
 * A small, dependency-free publish/subscribe message bus (uORB/PX4 style) tuned for
 * high-rate continuous data acquisition:
 *
 *   - Variable-length messages (ddaq_publish(id, data, len))
 *   - lwIP-pbuf-like memory: size-segregated static pools + reference-counted,
 *     borrowed message blocks (zero-copy read, ISR-safe, no runtime malloc)
 *   - Two subscription modes:
 *       DDAQ_MODE_LATEST  blackboard: always the newest message (slow consumers
 *                       may skip intermediate messages)
 *       DDAQ_MODE_QUEUE   ordered: every committed message is consumed in order
 *   - Backpressure: when a topic's ring is full, the oldest committed block with
 *     no outstanding references is evicted (drop-oldest); publish() returns
 *     -RT_EFULL only when no block can be reclaimed.
 *
 * Combined with the acquisition-thread template (ddaq_acq_start()) and the sensor v2
 * device framework, this forms a unified, buffered, asynchronous continuous data
 * acquisition layer.
 */

#ifndef __DDAQ_H__
#define __DDAQ_H__

#include <rtthread.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Invalid topic id / subscribe handle */
#define DDAQ_TOPIC_INVALID        ((rt_uint16_t)0xFFFF)
#define DDAQ_HANDLE_INVALID       (-1)

/* Topic id accessor: DDAQ_ID(name) expands to the enumerator DDAQ_ID_<name> */
#define DDAQ_ID(name)             DDAQ_ID_##name

/* Topic metadata: name, maximum message size, committed-block ring depth */
struct ddaq_topic_meta
{
    const char *name;
    rt_size_t   max_size;
    rt_size_t   queue_depth;
};

/* Subscription mode */
enum ddaq_sub_mode
{
    DDAQ_MODE_LATEST = 0,     /* blackboard: always the newest message */
    DDAQ_MODE_QUEUE,          /* ordered: consume every message in order */
};

/* A borrowed (zero-copy) message block; must be paired with ddaq_release() */
struct ddaq_block
{
    const void *data;
    rt_size_t   len;
};

/* ===================== Topic registry ===================== */
/* The generated topic table (ddaq_topics.h) defines:
 *   static const struct ddaq_topic_meta ddaq_topics[DDAQ_TOPIC_COUNT];
 *   enum ddaq_topic_id { DDAQ_ID_<name> = n, ..., DDAQ_ID_COUNT }; */
rt_uint16_t ddaq_topic_find(const char *name);

/* ===================== Publish / Subscribe ===================== */
/* Publish a variable-length message; all subscribers are notified asynchronously.
 * The payload is copied once into a pooled block. */
rt_err_t   ddaq_publish(rt_uint16_t id, const void *data, rt_size_t len);

/* Subscribe to a topic in the given mode; returns a handle (>=0) or DDAQ_HANDLE_INVALID */
rt_int32_t ddaq_subscribe(rt_uint16_t id, enum ddaq_sub_mode mode);

/* Release a subscription handle */
rt_err_t   ddaq_unsubscribe(rt_int32_t handle);

/* Block until a new message is available or the timeout expires
 * (rt_tick_t, RT_WAITING_FOREVER allowed). */
rt_err_t   ddaq_wait(rt_int32_t handle, rt_int32_t timeout);

/* Zero-copy read: returns a borrowed block. You MUST call ddaq_release() when done.
 *  - LATEST: the newest committed message
 *  - QUEUE : the next unconsumed message (advances the subscription cursor) */
rt_err_t   ddaq_borrow(rt_int32_t handle, struct ddaq_block *blk);

/* Release a borrowed block (returns it to the pool when its refcount drops to 0) */
rt_err_t   ddaq_release(rt_int32_t handle, struct ddaq_block *blk);

/* Convenience snapshot: borrow -> copy up to size bytes -> release */
rt_err_t   ddaq_copy(rt_int32_t handle, void *dst, rt_size_t size);

/* Register a callback invoked (in the publisher's context) on every update */
rt_err_t   ddaq_set_update_callback(rt_int32_t handle, void (*callback)(void *arg), void *arg);

/* ===================== Acquisition thread template =====================
 * A generic thread that continuously reads a device (e.g. a sensor v2 device opened
 * by the application) and publishes each read result to the given topic.
 * The device must have been opened by the caller before ddaq_acq_start(). */
rt_err_t   ddaq_acq_start(const char *dev_name, rt_uint16_t topic_id, rt_uint32_t interval_ms);
rt_err_t   ddaq_acq_stop(void);
rt_bool_t  ddaq_acq_is_running(void);

#ifdef __cplusplus
}
#endif

#endif /* __DDAQ_H__ */
