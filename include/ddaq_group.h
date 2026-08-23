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
 * @file ddaq_group.h
 * @brief Multi-source group acquisition for DeanDAQ
 *
 * DEPRECATED: this module is superseded by the DeanAcq virtual acquisition
 * device (dacq) in the DeanAcq package, which offers the same aggregation with
 * per-source sample-rate handling, device ownership and a DeanDAQ adapter.
 * Kept for compatibility; new designs should use DeanAcq.
 *
 * A group is a "combined sampling device": it registers several sampling
 * sources (chip drivers such as ads128x instances, sensors, ...) and assembles
 * one frame per collect cycle. Sources may differ in model, sample rate and
 * channel count - each source reports its latest sample (snapshot semantics),
 * so asynchronous sources are supported naturally. Synchronous (iso-synchronous)
 * acquisition is achieved by triggering the group from a shared timing source
 * (SYNC-aligned DRDY ISR, timer, ...).
 */

#ifndef __DDAQ_GROUP_H__
#define __DDAQ_GROUP_H__

#include <rtthread.h>
#include "ddaq.h"

/* Compile-time limits (set by Kconfig, defaults when unset) */
#ifndef DDAQ_GROUP_MAX_SOURCES
#define DDAQ_GROUP_MAX_SOURCES      8
#endif
#ifndef DDAQ_GROUP_MAX_CHANNELS
#define DDAQ_GROUP_MAX_CHANNELS     16
#endif

/* A sampling source: any chip/sensor that can report its latest sample(s).
 * `sample` must fill `channels` int32 values and is called from the group
 * worker context (thread). One ADS128x device is a typical 1-channel source. */
struct ddaq_group_source
{
    const char *name;                       /* informational */
    rt_uint8_t channels;                    /* 1 .. DDAQ_GROUP_MAX_CHANNELS */
    rt_err_t (*sample)(void *arg, rt_int32_t *out);  /* fill `channels` values */
    void *arg;
};

/* Built-in frame layout published on the group topic:
 *
 *   offset 0: rt_uint64_t timestamp   (rt_tick_get() at collect time)
 *   offset 8: rt_int32_t  ch[0]       (source 0)
 *   ...        rt_int32_t  ch[N-1]    (last source channel)
 *
 * i.e. 8 + 4 * total_channels bytes per frame. The application must define a
 * .msg matching this layout:
 *
 *   uint64 timestamp
 *   int32  ch[<total_channels>]
 *
 * and its max_size must be >= batch * (8 + 4 * total_channels). */
struct ddaq_group
{
    const char *name;                       /* informational */
    struct rt_semaphore trigger;            /* external/manual trigger */
    struct rt_thread *thread;               /* worker thread (running) */
    rt_uint16_t topic_id;
    rt_uint16_t batch;                      /* frames per ddaq_publish() */
    rt_uint32_t interval_ms;                /* poll/fallback interval */
    volatile rt_bool_t stop;
    rt_uint8_t source_count;
    rt_uint8_t total_channels;              /* sum of source channels */
    struct ddaq_group_source sources[DDAQ_GROUP_MAX_SOURCES];
};

/* Reset a group descriptor (name copied by reference; keep it alive). */
rt_err_t  ddaq_group_init(struct ddaq_group *g, const char *name);

/* Register a sampling source. Returns -RT_EFULL when out of source slots or
 * -RT_EINVAL when the channel budget would be exceeded. */
rt_err_t  ddaq_group_add(struct ddaq_group *g, const struct ddaq_group_source *src);

/* Total channel count of the group frame. */
rt_uint8_t ddaq_group_channels(const struct ddaq_group *g);

/* Collect one frame now (snapshot of every source). `frame` must hold at
 * least 8 + 4 * total_channels bytes. Never blocks inside sources. */
rt_err_t  ddaq_group_collect(struct ddaq_group *g, void *frame);

/* Wake the group worker immediately (e.g. from a data-ready ISR) so it
 * collects a frame without waiting for the next interval tick. */
rt_err_t  ddaq_group_trigger(struct ddaq_group *g);

/* Start the worker: collects on interval_ms ticks and on every trigger, packs
 * `batch` frames and publishes them with one ddaq_publish() call. The publish
 * rate is collect rate / batch. */
rt_err_t  ddaq_group_start(struct ddaq_group *g, rt_uint16_t topic_id,
                           rt_uint32_t interval_ms, rt_uint16_t batch);
rt_err_t  ddaq_group_stop(struct ddaq_group *g);
rt_bool_t ddaq_group_is_running(const struct ddaq_group *g);

#endif /* __DDAQ_GROUP_H__ */
