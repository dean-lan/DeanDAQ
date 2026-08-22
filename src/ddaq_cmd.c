/*
 * Copyright (c) 2026, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-08-22     dean-lan     first version
 */

#include <stdlib.h>
#include <rtdbg.h>
#include <rtdevice.h>
#include "ddaq.h"
#include "ddaq_topics.h"

/* ddaq_list: list all registered topics */
static int ddaq_list(int argc, char *argv[])
{
    rt_uint16_t i;

    RT_UNUSED(argc);
    RT_UNUSED(argv);

    rt_kprintf("%-16s %-8s %-6s\n", "topic", "max_size", "queue");
    for (i = 0; i < DDAQ_TOPIC_COUNT; i++)
    {
        rt_kprintf("%-16s %-8d %-6d\n",
                   ddaq_topics[i].name,
                   (int)ddaq_topics[i].max_size,
                   (int)ddaq_topics[i].queue_depth);
    }
    return RT_EOK;
}
MSH_CMD_EXPORT(ddaq_list, ddaq: list all registered topics);

/* ddaq_listener <topic> [hz]: subscribe to a topic and print raw message dumps */
static int ddaq_listener(int argc, char *argv[])
{
    rt_uint16_t id;
    rt_int32_t handle;
    struct ddaq_block blk;
    rt_uint32_t hz = 1;
    int i, j;

    if (argc < 2)
    {
        rt_kprintf("usage: ddaq_listener <topic> [hz]\n");
        return -RT_EINVAL;
    }

    id = ddaq_topic_find(argv[1]);
    if (id == DDAQ_TOPIC_INVALID)
    {
        rt_kprintf("ddaq: topic %s not found\n", argv[1]);
        return -RT_EINVAL;
    }
    if (argc >= 3)
    {
        hz = (rt_uint32_t)atoi(argv[2]);
    }
    if (hz == 0)
    {
        hz = 1;
    }

    handle = ddaq_subscribe(id, DDAQ_MODE_LATEST);
    if (handle == DDAQ_HANDLE_INVALID)
    {
        return -RT_ERROR;
    }

    rt_kprintf("ddaq: listening %s (max %d B, %u Hz), 20 samples max\n",
               argv[1], (int)ddaq_topics[id].max_size, hz);

    for (i = 0; i < 20; i++)
    {
        if (ddaq_wait(handle, RT_WAITING_FOREVER) != RT_EOK)
        {
            break;
        }
        if (ddaq_borrow(handle, &blk) != RT_EOK)
        {
            continue;
        }
        rt_kprintf("[%02d] len=%d: ", i, (int)blk.len);
        for (j = 0; j < (int)blk.len; j++)
        {
            rt_kprintf("%02X ", ((const rt_uint8_t *)blk.data)[j]);
        }
        rt_kprintf("\n");
        ddaq_release(handle, &blk);
        rt_thread_mdelay(1000 / hz);
    }

    ddaq_unsubscribe(handle);
    return RT_EOK;
}
MSH_CMD_EXPORT(ddaq_listener, ddaq: listen to a topic and dump messages);

/* ddaq_acq <dev> <topic> <interval_ms> | ddaq_acq stop */
static int ddaq_acq(int argc, char *argv[])
{
    rt_uint16_t id;

    if (argc >= 2 && rt_strcmp(argv[1], "stop") == 0)
    {
        return ddaq_acq_stop();
    }
    if (argc < 4)
    {
        rt_kprintf("usage: ddaq_acq <dev> <topic> <interval_ms>\n");
        rt_kprintf("       ddaq_acq stop\n");
        return -RT_EINVAL;
    }

    id = ddaq_topic_find(argv[2]);
    if (id == DDAQ_TOPIC_INVALID)
    {
        rt_kprintf("ddaq: topic %s not found\n", argv[2]);
        return -RT_EINVAL;
    }

    return ddaq_acq_start(argv[1], id, (rt_uint32_t)atoi(argv[3]));
}
MSH_CMD_EXPORT(ddaq_acq, ddaq: start/stop the acquisition thread template);
