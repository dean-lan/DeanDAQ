# DEANDAQ

## 1. Introduction

**DeanDAQ** (API prefix `ddaq_`) is an RT-Thread software package that provides
a lightweight, dependency-free **publish/subscribe data-acquisition bus** (uORB/PX4
style) plus a generic **acquisition thread template**. It is designed for efficient
continuous data acquisition: sensor or ADC drivers publish samples, any number of
application threads subscribe and consume them independently with unified buffering
and asynchronous notification.

### Feature summary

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

### License

- Apache-2.0, see `LICENSE`.

## 2. How to Get

1. In menuconfig:

```
RT-Thread online packages
    peripheral libraries and drivers  --->
        [*] DeanDAQ: DDAQ publish/subscribe data-acquisition bus + acquisition framework
```

2. Save and run `pkgs --update`. Requires the RT-Thread heap (`RT_USING_HEAP`).

## 3. Defining a Topic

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

## 4. Usage

### 4.1 Publisher

```c
struct example_s msg;

msg.timestamp = rt_tick_get();
msg.value = 42;
ddaq_publish(DDAQ_ID(example), &msg, sizeof(msg));
```

### 4.2 Subscriber (blocking, zero-copy)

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

Use `DDAQ_MODE_QUEUE` instead if you need every committed message in order
(e.g. sample-loss-free acquisition).

### 4.3 Subscriber (callback)

```c
static void on_data(void *arg) { ... }           /* runs in the publisher's context */

ddaq_set_update_callback(h, on_data, RT_NULL);
```

### 4.4 Acquisition thread template

```c
rt_device_t dev = rt_device_find("adc_ads128x");  /* open it first */
rt_device_open(dev, RT_DEVICE_OFLAG_RDONLY);

ddaq_acq_start("adc_ads128x", DDAQ_ID(example), 100);  /* 100 ms interval */
...
ddaq_acq_stop();
```

## 5. msh Commands

```
msh > ddaq_list                    # list registered topics
msh > ddaq_listener example 1      # subscribe & dump messages (1 Hz)
msh > ddaq_acq adc_ads128x example 100
msh > ddaq_acq stop
msh > ddaq_sample                  # built-in publish/subscribe demo
```

## 6. File Layout

```
DeanDAQ/
├── include/
│   ├── ddaq.h           # Public API (bus core + acquisition template)
│   └── ddaq_topics.h    # Generated: structs, topic id enum, meta table
├── src/
│   ├── ddaq.c           # Bus core implementation
│   ├── ddaq_acq.c       # Acquisition thread template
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

## 7. Notes

- **Memory**: three static size pools (Kconfig `DDAQ_POOLx_SIZE/COUNT`) hold all message
  blocks. Choose sizes to cover your topics' `max_size` and enough blocks for the
  aggregate publish rate and the number of in-flight borrowed blocks
  (rule of thumb: `pool blocks >= subscribers + 1` for steady state).
- **Zero-copy contract**: a borrowed `struct ddaq_block` must be paired with
  `ddaq_release()`; never hold a borrowed block across a blocking operation, and never
  release twice.
- **QUEUE mode** consumes in order but is bounded by the ring depth; if the ring
  wraps, the oldest un-read messages are skipped (a slow QUEUE consumer loses the
  oldest data first).
- **ISR safety**: publishing is malloc-free and lock-light, suitable for a data-ready
  ISR. The `ddaq_set_update_callback()` callback runs in the publisher's context; keep
  it short or defer work to a thread.
- The acquisition template uses polling reads; for interrupt/FIFO-driven acquisition,
  feed `ddaq_publish()` directly from your sensor ISR/thread instead.

## 8. Contact & Thanks

- Maintainer: [dean-lan](https://github.com/dean-lan)
- Inspired by PX4 uORB and the [esp-uorb](https://gitee.com/yihua-wang/esp-uorb) port.
