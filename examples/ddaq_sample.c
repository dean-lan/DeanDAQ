/*
 * Copyright (c) 2026, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-08-22     dean-lan     first version
 */

#include <rtthread.h>
#include "ddaq.h"
#include "ddaq_topics.h"

/* Publisher thread: publishes a struct example_s message every 100ms */
static void ddaq_pub_entry(void *param)
{
    struct example_s msg;
    rt_uint32_t n = 0;

    RT_UNUSED(param);

    while (1)
    {
        msg.timestamp = rt_tick_get();
        msg.value = (rt_int32_t)n++;
        ddaq_publish(DDAQ_ID(example), &msg, sizeof(msg));
        rt_thread_mdelay(100);
    }
}

/* Subscriber thread: waits for updates asynchronously and reads the latest block
 * through a zero-copy borrow */
static void ddaq_sub_entry(void *param)
{
    struct ddaq_block blk;
    rt_int32_t handle;

    RT_UNUSED(param);

    handle = ddaq_subscribe(DDAQ_ID(example), DDAQ_MODE_LATEST);
    if (handle == DDAQ_HANDLE_INVALID)
    {
        rt_kprintf("ddaq sample: subscribe failed\n");
        return;
    }

    while (1)
    {
        ddaq_wait(handle, RT_WAITING_FOREVER);
        if (ddaq_borrow(handle, &blk) == RT_EOK)
        {
            rt_kprintf("ddaq sample: value=%d\n",
                       ((const struct example_s *)blk.data)->value);
            ddaq_release(handle, &blk);
        }
    }
}

static int ddaq_sample(int argc, char *argv[])
{
    rt_thread_t t;

    RT_UNUSED(argc);
    RT_UNUSED(argv);

    t = rt_thread_create("ddaq_pub", ddaq_pub_entry, RT_NULL,
                         1024, RT_THREAD_PRIORITY_MAX / 2, 20);
    if (t != RT_NULL)
    {
        rt_thread_startup(t);
    }

    t = rt_thread_create("ddaq_sub", ddaq_sub_entry, RT_NULL,
                         1024, RT_THREAD_PRIORITY_MAX / 2 - 1, 20);
    if (t != RT_NULL)
    {
        rt_thread_startup(t);
    }

    return RT_EOK;
}
MSH_CMD_EXPORT(ddaq_sample, ddaq: publish/subscribe sample);
