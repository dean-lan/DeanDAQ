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
#include "ddaq_group.h"

#if defined(DDAQ_USING_GROUP)

#ifndef DDAQ_GROUP_STACK_SIZE
#define DDAQ_GROUP_STACK_SIZE       2048
#endif
#ifndef DDAQ_GROUP_MAX_BATCH
#define DDAQ_GROUP_MAX_BATCH        16
#endif

/* ===================== Group management ===================== */
rt_err_t ddaq_group_init(struct ddaq_group *g, const char *name)
{
    if (g == RT_NULL)
    {
        return -RT_EINVAL;
    }
    rt_memset(g, 0, sizeof(*g));
    g->name = name;
    return RT_EOK;
}

rt_err_t ddaq_group_add(struct ddaq_group *g, const struct ddaq_group_source *src)
{
    if (g == RT_NULL || src == RT_NULL || src->sample == RT_NULL || src->channels == 0)
    {
        return -RT_EINVAL;
    }
    if (g->source_count >= DDAQ_GROUP_MAX_SOURCES)
    {
        LOG_E("ddaq_group: too many sources (DDAQ_GROUP_MAX_SOURCES=%d)", DDAQ_GROUP_MAX_SOURCES);
        return -RT_EFULL;
    }
    if ((rt_uint16_t)g->total_channels + src->channels > DDAQ_GROUP_MAX_CHANNELS)
    {
        LOG_E("ddaq_group: channel budget exceeded (DDAQ_GROUP_MAX_CHANNELS=%d)", DDAQ_GROUP_MAX_CHANNELS);
        return -RT_EINVAL;
    }

    g->sources[g->source_count] = *src;
    g->source_count++;
    g->total_channels = (rt_uint8_t)(g->total_channels + src->channels);
    return RT_EOK;
}

rt_uint8_t ddaq_group_channels(const struct ddaq_group *g)
{
    return g ? g->total_channels : 0;
}

/* ===================== Frame collection =====================
 * Snapshot semantics: every source reports its latest sample. A source that
 * fails or has no new data contributes zeros (never blocks the group). */
rt_err_t ddaq_group_collect(struct ddaq_group *g, void *frame)
{
    rt_uint8_t *p = (rt_uint8_t *)frame;
    rt_int32_t ch[DDAQ_GROUP_MAX_CHANNELS];
    rt_uint64_t ts;
    rt_uint8_t i, ch_idx = 0;

    if (g == RT_NULL || frame == RT_NULL)
    {
        return -RT_EINVAL;
    }

    ts = rt_tick_get();
    rt_memcpy(p, &ts, sizeof(ts));
    p += sizeof(ts);

    for (i = 0; i < g->source_count; i++)
    {
        rt_err_t ret;

        ret = g->sources[i].sample(g->sources[i].arg, &ch[ch_idx]);
        if (ret != RT_EOK)
        {
            rt_memset(&ch[ch_idx], 0, (rt_size_t)g->sources[i].channels * sizeof(rt_int32_t));
        }
        ch_idx = (rt_uint8_t)(ch_idx + g->sources[i].channels);
    }
    rt_memcpy(p, ch, (rt_size_t)ch_idx * sizeof(rt_int32_t));
    return RT_EOK;
}

rt_err_t ddaq_group_trigger(struct ddaq_group *g)
{
    if (g == RT_NULL || g->thread == RT_NULL)
    {
        return -RT_ERROR;
    }
    rt_sem_release(&g->trigger);
    return RT_EOK;
}

/* ===================== Group worker ===================== */
static void ddaq_group_entry(void *param)
{
    struct ddaq_group *g = (struct ddaq_group *)param;
    rt_size_t frame_size = sizeof(rt_uint64_t) + (rt_size_t)g->total_channels * sizeof(rt_int32_t);
    rt_uint8_t *buf;
    rt_uint16_t fi = 0;

    buf = (rt_uint8_t *)rt_malloc(frame_size * g->batch);
    if (buf == RT_NULL)
    {
        LOG_E("ddaq_group: no memory for %d frames", g->batch);
        g->thread = RT_NULL;
        return;
    }

    LOG_I("ddaq_group: %s started (sources=%u channels=%u topic=%u batch=%u interval=%ums)",
          g->name, g->source_count, g->total_channels, g->topic_id, g->batch, g->interval_ms);

    while (!g->stop)
    {
        /* Wake on every external trigger, with the poll interval as fallback. */
        rt_sem_take(&g->trigger, rt_tick_from_millisecond(g->interval_ms));

        ddaq_group_collect(g, buf + (rt_size_t)fi * frame_size);
        fi++;
        if (fi >= g->batch)
        {
            ddaq_publish(g->topic_id, buf, (rt_size_t)fi * frame_size);
            fi = 0;
        }
    }

    if (fi > 0)
    {
        ddaq_publish(g->topic_id, buf, (rt_size_t)fi * frame_size);
    }
    rt_free(buf);
    g->thread = RT_NULL;
    LOG_I("ddaq_group: %s stopped", g->name);
}

rt_err_t ddaq_group_start(struct ddaq_group *g, rt_uint16_t topic_id,
                          rt_uint32_t interval_ms, rt_uint16_t batch)
{
    if (g == RT_NULL)
    {
        return -RT_EINVAL;
    }
    if (g->thread != RT_NULL)
    {
        return -RT_EBUSY;
    }
    if (g->source_count == 0)
    {
        LOG_E("ddaq_group: no source registered");
        return -RT_EINVAL;
    }
    if (batch == 0 || batch > DDAQ_GROUP_MAX_BATCH)
    {
        return -RT_EINVAL;
    }

    g->topic_id = topic_id;
    g->interval_ms = interval_ms;
    g->batch = batch;
    g->stop = RT_FALSE;
    rt_sem_init(&g->trigger, "dgtrig", 0, RT_IPC_FLAG_FIFO);

    g->thread = rt_thread_create("dgroup", ddaq_group_entry, g,
                                 DDAQ_GROUP_STACK_SIZE,
                                 RT_THREAD_PRIORITY_MAX / 2, 20);
    if (g->thread == RT_NULL)
    {
        LOG_E("ddaq_group: create thread failed");
        return -RT_ENOMEM;
    }
    rt_thread_startup(g->thread);
    return RT_EOK;
}

rt_err_t ddaq_group_stop(struct ddaq_group *g)
{
    if (g == RT_NULL || g->thread == RT_NULL)
    {
        return -RT_ERROR;
    }
    g->stop = RT_TRUE;
    rt_sem_release(&g->trigger);    /* wake the worker so it can exit */
    return RT_EOK;
}

rt_bool_t ddaq_group_is_running(const struct ddaq_group *g)
{
    return (g != RT_NULL) && (g->thread != RT_NULL);
}

#endif /* defined(DDAQ_USING_GROUP) */
