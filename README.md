# DEANDAQ

[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![Language](https://img.shields.io/badge/language-C-blue.svg)]()
[![Platform](https://img.shields.io/badge/platform-RT--Thread-orange.svg)](https://www.rt-thread.org/)
[![DeanAcq-dev](https://img.shields.io/badge/deanacq--dev-companion-green.svg)](https://github.com/dean-lan/DeanAcq-dev)

**English** | [中文](README_zh.md)

## 1. Introduction

**DeanDAQ** (API prefix `ddaq_`) is an RT-Thread software package that provides
a lightweight, dependency-free **publish/subscribe data-acquisition bus** (uORB/PX4
style) plus a generic **acquisition thread template**. It is designed for efficient
continuous data acquisition: sensor or ADC drivers publish samples, any number of
application threads subscribe and consume them independently with unified buffering
and asynchronous notification.

It is the acquisition backbone of the [DeanAcq-dev](https://github.com/dean-lan/DeanAcq-dev)
driver ecosystem: DRDY-driven samples are published with zero-copy delivery.

### License

- Apache-2.0, see `LICENSE`.

## 2. Quick Start

```c
/* 1. Publish a sample (e.g. from an acquisition thread) */
struct example_s msg;

msg.timestamp = rt_tick_get();
msg.value = 42;
ddaq_publish(DDAQ_ID(example), &msg, sizeof(msg));

/* 2. Subscribe and read it with zero-copy borrow */
rt_int32_t h = ddaq_subscribe(DDAQ_ID(example), DDAQ_MODE_LATEST);
struct ddaq_block blk;

ddaq_wait(h, RT_WAITING_FOREVER);
if (ddaq_borrow(h, &blk) == RT_EOK)
{
    process(blk.data, blk.len);   /* read in place, no copy */
    ddaq_release(h, &blk);        /* return the block to the pool */
}
```

## 3. Feature Summary

- **uORB-style bus core**: `ddaq_publish()` / `ddaq_subscribe()` / `ddaq_wait()` /
  `ddaq_borrow()` / `ddaq_release()` / `ddaq_copy()` / `ddaq_set_update_callback()`
- **Variable-length messages**: `ddaq_publish(id, data, len)`
- **Zero-copy, ISR-safe**: lwIP-pbuf-like size-segregated static block pools with
  reference counting; subscribers borrow blocks (`ddaq_borrow`) and read in place, no
  per-subscriber copy, no runtime malloc on the data path
- **Two subscription modes**: `DDAQ_MODE_LATEST` (blackboard, may skip frames) and
  `DDAQ_MODE_QUEUE` (ordered, consumes every committed message)
- **Backpressure**: ring-full evicts the oldest un-referenced committed block
  (drop-oldest); `ddaq_publish()` returns `-RT_EFULL` only when no block is reclaimable
- **Topic registry** generated from `.msg` message definitions by `tools/ddaq_gen.py`
- **Acquisition thread template** (`ddaq_acq_start()`) that continuously reads a device
  (e.g. a sensor v2 device) and publishes to a topic
- **Multi-source group acquisition** (`ddaq_group`): a "combined sampling device"
  that registers heterogeneous sources (mixed chip models / sample rates) and
  publishes aligned frames (timestamp + one sample per source channel)
- **msh debug commands**: `ddaq_list`, `ddaq_listener`, `ddaq_acq`

### Layering

```
Application    subscriber threads (any number)
   |  async notification (semaphore / callback)
Middleware     ddaq pub/sub bus: topic registry + zero-copy pooled blocks
   |
Acquisition    ddaq_acq thread template: read device -> publish
   |
Device         RT-Thread device / sensor v2 framework
   |
Hardware       chip drivers (e.g. ads128x)
```

## 4. How to Get

1. In menuconfig:

```
RT-Thread online packages
    peripheral libraries and drivers  --->
        [*] DeanDAQ: DDAQ publish/subscribe data-acquisition bus + acquisition framework
            [*] Enable msh debug commands (ddaq_list / ddaq_listener / ddaq_acq)
            [*] Enable the acquisition thread template
            [ ] Enable the multi-source group acquisition (ddaq_group)
            [ ] Enable sample command (ddaq_sample)
            Maximum number of subscribers (8) --->
            Maximum ring depth per topic (8) --->
            Pool 0 block size (bytes) (64) --->
            Pool 0 block count (8) --->
            Pool 1 block size (bytes) (256) --->
            Pool 1 block count (4) --->
            Pool 2 block size (bytes) (1024) --->
            Pool 2 block count (2) --->
```

2. Save and run `pkgs --update`. Requires the RT-Thread heap (`RT_USING_HEAP`).

## 5. Defining a Topic

1. Write a message definition in `msg/` (see `msg/example.msg`):

```
uint64 timestamp
int32 value
```

Optional directives: `# queue 8` (ring depth) and `# max_size 512` (payload cap,
defaults to `sizeof` the generated struct).

2. Generate the topic header:

```
python3 tools/ddaq_gen.py msg/example.msg include/ddaq_topics.h
```

3. Include it in your code:

```c
#include <ddaq.h>
#include <ddaq_topics.h>
```

`ddaq_topics.h` provides the message struct (`struct example_s`), the topic id enum
(`DDAQ_ID(example)`) and the `ddaq_topics[]` metadata table.

## 6. Usage

### 6.1 Publisher

```c
struct example_s msg;

msg.timestamp = rt_tick_get();
msg.value = 42;
ddaq_publish(DDAQ_ID(example), &msg, sizeof(msg));
```

### 6.2 Subscriber (blocking, zero-copy)

```c
rt_int32_t h = ddaq_subscribe(DDAQ_ID(example), DDAQ_MODE_LATEST);
struct ddaq_block blk;

while (1)
{
    ddaq_wait(h, RT_WAITING_FOREVER);              /* async: blocked until a new sample */
    if (ddaq_borrow(h, &blk) == RT_EOK)            /* zero-copy read */
    {
        process(blk.data, blk.len);              /* read in place ... */
        ddaq_release(h, &blk);                     /* ... then release */
    }
}
```

### 6.3 Subscriber (callback)

```c
static void on_data(void *arg) { ... }           /* runs in the publisher's context */

ddaq_set_update_callback(h, on_data, RT_NULL);
```

### 6.4 Acquisition Thread Template

```c
rt_device_t dev = rt_device_find("adc_ads128x");  /* open it first */
rt_device_open(dev, RT_DEVICE_OFLAG_RDONLY);

ddaq_acq_start("adc_ads128x", DDAQ_ID(example), 100);  /* 100 ms interval */
...
ddaq_acq_stop();
```

### 6.5 Selecting a Subscription Mode

| Mode | Semantics | Best for |
| ---- | --------- | -------- |
| `DDAQ_MODE_LATEST` | Blackboard: always returns the newest committed frame, older frames may be skipped | Status/display refresh, control loops, "latest value wins" |
| `DDAQ_MODE_QUEUE` | Ordered: consumes every committed frame, bounded by the ring depth | Lossless acquisition, data logging, post-processing |

### 6.6 Multi-Source Group Acquisition (ddaq_group) — DEPRECATED

> Deprecated: superseded by the [DeanAcq](https://github.com/dean-lan/DeanAcq)
> virtual acquisition device (dacq), which offers the same aggregation with
> per-source sample-rate handling, device ownership and a DeanDAQ adapter.
> Kept for compatibility; new designs should use DeanAcq.

A "combined sampling device": register heterogeneous sources (different chip
models, sample rates, channel counts) and the group publishes one aligned frame
per collect cycle - a timestamp plus one sample per source channel. Each source
reports its latest sample (snapshot semantics), so asynchronous sources work
naturally; iso-synchronous acquisition is achieved by triggering the group from
a shared timing source (e.g. a SYNC-aligned DRDY ISR).

```c
#include <ddaq.h>
#include <ddaq_group.h>

static rt_err_t adc_source_sample(void *arg, rt_int32_t *out)
{
    ads128x_device_t dev = (ads128x_device_t)arg;   /* ads128x_get(idx) */
    *out = ads128x_read_data(dev);
    return RT_EOK;
}

struct ddaq_group group;
struct ddaq_group_source s0 = { "ads1282a", 1, adc_source_sample, dev0 };
struct ddaq_group_source s1 = { "ads1282b", 1, adc_source_sample, dev1 };

ddaq_group_init(&group, "seismic");
ddaq_group_add(&group, &s0);
ddaq_group_add(&group, &s1);

/* frame layout: uint64 timestamp + int32 ch[2]; topic .msg must match */
ddaq_group_start(&group, DDAQ_ID(seismic), 1, 8);   /* 1 ms poll, 8 frames/publish */
```

Frame layout published on the topic (per frame):

```
offset 0: rt_uint64_t timestamp      -- rt_tick_get() at collect time
offset 8: rt_int32_t  ch[0]          -- source 0
...         rt_int32_t  ch[N-1]      -- last source channel
```

Define the topic `.msg` accordingly (`uint64 timestamp` + `int32 ch[N]`, and
`max_size >= batch * (8 + 4 * N)`). For precise timing, call
`ddaq_group_trigger()` from a data-ready ISR instead of relying on the poll
interval. Stop with `ddaq_group_stop()`.

## 7. Memory Configuration

All message blocks come from three static size-segregated pools (no runtime malloc
on the data path). Size pools by your topics' `max_size` and count by the aggregate
publish rate and the number of in-flight borrowed blocks:

```kconfig
DDAQ_POOL0_SIZE = 64     DDAQ_POOL0_COUNT = 8    /* small high-rate topics */
DDAQ_POOL1_SIZE = 256    DDAQ_POOL1_COUNT = 4    /* medium messages        */
DDAQ_POOL2_SIZE = 1024   DDAQ_POOL2_COUNT = 2    /* large low-rate frames  */
```

Rule of thumb for steady state: `pool blocks >= subscribers + 1` so that every
subscriber can hold a borrowed block while the ring stays writable.

## 8. msh Commands

```
msh > ddaq_list                    # list registered topics
msh > ddaq_listener example 1      # subscribe & dump messages (1 Hz, max 20)
msh > ddaq_acq adc_ads128x example 100   # acquisition thread template
msh > ddaq_acq stop
msh > ddaq_sample                  # built-in publish/subscribe demo
```

*Example output*:

```
msh > ddaq_list
topic            max_size queue
example          8        1

msh > ddaq_listener example 1
ddaq: listening example (max 8 B, 1 Hz), 20 samples max
[00] len=8: 5C 02 00 00 2A 00 00 00
[01] len=8: 5D 02 00 00 2B 00 00 00
```

## 9. File Layout

```
DeanDAQ/
├── include/
│   ├── ddaq.h           # Public API (bus core + acquisition template)
│   ├── ddaq_group.h     # Multi-source group acquisition API
│   └── ddaq_topics.h    # Generated: structs, topic id enum, meta table
├── src/
│   ├── ddaq.c           # Bus core implementation
│   ├── ddaq_acq.c       # Acquisition thread template
│   ├── ddaq_group.c     # Multi-source group acquisition
│   └── ddaq_cmd.c       # msh debug commands
├── msg/
│   └── example.msg         # Example message definition
├── tools/
│   └── ddaq_gen.py      # .msg -> ddaq_topics.h code generator
├── examples/
│   └── ddaq_sample.c
├── Kconfig
├── SConscript
└── README.md
```

## 10. Notes

- **Zero-copy contract**: a borrowed `struct ddaq_block` must be paired with
  `ddaq_release()`; never hold a borrowed block across a blocking operation, and never
  release twice.
- **QUEUE mode** consumes in order but is bounded by the ring depth; if the ring
  wraps, the oldest un-read messages are skipped (a slow QUEUE consumer loses the
  oldest data first).
- **ISR safety**: publishing is malloc-free and lock-light, suitable for a data-ready
  ISR (e.g. the ADS128x DRDY interrupt). The `ddaq_set_update_callback()` callback
  runs in the publisher's context; keep it short or defer work to a thread.
- The acquisition template uses polling reads; for interrupt/FIFO-driven acquisition,
  feed `ddaq_publish()` directly from your sensor ISR/thread instead.

## 11. Contact & Thanks

- Maintainer: [dean-lan](https://github.com/dean-lan)
- Inspired by PX4 uORB and the [esp-uorb](https://gitee.com/yihua-wang/esp-uorb) port.
