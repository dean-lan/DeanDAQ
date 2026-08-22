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

#ifndef DDAQ_ACQ_STACK_SIZE
#define DDAQ_ACQ_STACK_SIZE       2048
#endif

struct ddaq_acq_param
{
    char dev_name[RT_NAME_MAX];
    rt_uint16_t topic_id;
    rt_uint32_t interval_ms;
};

static struct rt_thread *acq_thread = RT_NULL;
static struct ddaq_acq_param acq_param;
static rt_bool_t acq_stop = RT_FALSE;

static void ddaq_acq_entry(void *param)
{
    struct ddaq_acq_param *p = (struct ddaq_acq_param *)param;
    rt_device_t dev = rt_device_find(p->dev_name);
    rt_uint8_t *buf;
    rt_size_t cap = ddaq_topics[p->topic_id].max_size;

    if (dev == RT_NULL)
    {
        LOG_E("ddaq: acq device %s not found", p->dev_name);
        acq_thread = RT_NULL;
        return;
    }

    buf = rt_malloc(cap);
    if (buf == RT_NULL)
    {
        LOG_E("ddaq: acq no memory for %d bytes", cap);
        acq_thread = RT_NULL;
        return;
    }

    LOG_I("ddaq: acq started (dev=%s topic=%u interval=%ums)",
          p->dev_name, p->topic_id, p->interval_ms);

    while (!acq_stop)
    {
        rt_ssize_t n = rt_device_read(dev, 0, buf, cap);
        if (n > 0)
        {
            ddaq_publish(p->topic_id, buf, (rt_size_t)n);
        }
        rt_thread_mdelay(p->interval_ms);
    }

    rt_free(buf);
    acq_thread = RT_NULL;
    LOG_I("ddaq: acq stopped");
}

rt_err_t ddaq_acq_start(const char *dev_name, rt_uint16_t topic_id, rt_uint32_t interval_ms)
{
    if (acq_thread != RT_NULL)
    {
        return -RT_EBUSY;
    }
    if (topic_id >= DDAQ_TOPIC_COUNT)
    {
        return -RT_EINVAL;
    }

    acq_stop = RT_FALSE;
    rt_memset(&acq_param, 0, sizeof(acq_param));
    rt_strncpy(acq_param.dev_name, dev_name, RT_NAME_MAX - 1);
    acq_param.topic_id = topic_id;
    acq_param.interval_ms = interval_ms;

    acq_thread = rt_thread_create("ddaq_acq", ddaq_acq_entry, &acq_param,
                                  DDAQ_ACQ_STACK_SIZE,
                                  RT_THREAD_PRIORITY_MAX / 2, 20);
    if (acq_thread == RT_NULL)
    {
        LOG_E("ddaq: create acq thread failed");
        return -RT_ENOMEM;
    }
    rt_thread_startup(acq_thread);
    return RT_EOK;
}

rt_err_t ddaq_acq_stop(void)
{
    if (acq_thread == RT_NULL)
    {
        return -RT_ERROR;
    }
    acq_stop = RT_TRUE;
    return RT_EOK;
}

rt_bool_t ddaq_acq_is_running(void)
{
    return acq_thread != RT_NULL;
}
