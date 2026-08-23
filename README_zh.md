# DEANDAQ

[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![Language](https://img.shields.io/badge/language-C-blue.svg)]()
[![Platform](https://img.shields.io/badge/platform-RT--Thread-orange.svg)](https://www.rt-thread.org/)
[![DeanAcq-dev](https://img.shields.io/badge/deanacq--dev-companion-green.svg)](https://github.com/dean-lan/DeanAcq-dev)

[English](README.md) | **中文**

## 1. 简介

**DeanDAQ**（API 前缀 `ddaq_`）是一个 RT-Thread 软件包，提供轻量、无依赖的**发布/订阅数据采集总线**（uORB/PX4 风格）以及通用的**采集线程模板**。它面向高效的连续数据采集：传感器或 ADC 驱动发布样本，任意数量的应用线程独立订阅消费，具有统一的缓冲与异步通知。

它是 [DeanAcq-dev](https://github.com/dean-lan/DeanAcq-dev) 驱动生态的采集骨架：DRDY 驱动的样本以零拷贝方式发布。

### License

- Apache-2.0，见 `LICENSE`。

## 2. 快速开始

```c
/* 1. 发布一个样本（例如从采集线程） */
struct example_s msg;

msg.timestamp = rt_tick_get();
msg.value = 42;
ddaq_publish(DDAQ_ID(example), &msg, sizeof(msg));

/* 2. 订阅并以零拷贝 borrow 读取 */
rt_int32_t h = ddaq_subscribe(DDAQ_ID(example), DDAQ_MODE_LATEST);
struct ddaq_block blk;

ddaq_wait(h, RT_WAITING_FOREVER);
if (ddaq_borrow(h, &blk) == RT_EOK)
{
    process(blk.data, blk.len);   /* 原地读取，无拷贝 */
    ddaq_release(h, &blk);        /* 归还块到池 */
}
```

## 3. 特性摘要

- **uORB 风格总线核心**：`ddaq_publish()` / `ddaq_subscribe()` / `ddaq_wait()` / `ddaq_borrow()` / `ddaq_release()` / `ddaq_copy()` / `ddaq_set_update_callback()`
- **变长消息**：`ddaq_publish(id, data, len)`
- **零拷贝、ISR 安全**：类似 lwIP pbuf 的按大小分级的静态块池 + 引用计数；订阅者 borrow 块原地读取，无逐订阅者拷贝，数据路径无运行时 malloc
- **两种订阅模式**：`DDAQ_MODE_LATEST`（黑板式，可能跳帧）与 `DDAQ_MODE_QUEUE`（有序，逐条消费）
- **背压**：环满时淘汰最旧的无引用已提交块（drop-oldest）；仅当无块可回收时 `ddaq_publish()` 返回 `-RT_EFULL`
- **topic 注册表**：由 `tools/ddaq_gen.py` 从 `.msg` 消息定义生成
- **采集线程模板**（`ddaq_acq_start()`）：持续读取设备（如 sensor v2 设备）并发布到 topic
- **多源组采集**（`ddaq_group`，已废弃，见 6.6）："组合采样设备"
- **msh 调试命令**：`ddaq_list`、`ddaq_listener`、`ddaq_acq`

### 分层

```
Application    订阅者线程（任意数量）
   |  异步通知（信号量 / 回调）
Middleware     ddaq 发布/订阅总线：topic 注册表 + 零拷贝块池
   |
Acquisition    ddaq_acq 线程模板：读设备 -> 发布
   |
Device         RT-Thread 设备 / sensor v2 框架
   |
Hardware       芯片驱动（如 ads128x）
```

## 4. 如何获取

1. 在 menuconfig 中配置：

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

2. 保存并运行 `pkgs --update`。需要 RT-Thread 堆（`RT_USING_HEAP`）。

## 5. 定义 Topic

1. 在 `msg/` 中编写消息定义（见 `msg/example.msg`）：

```
uint64 timestamp
int32 value
```

可选指令：`# queue 8`（环深度）与 `# max_size 512`（负载上限，默认为生成结构体的 `sizeof`）。

2. 生成 topic 头文件：

```
python3 tools/ddaq_gen.py msg/example.msg include/ddaq_topics.h
```

3. 在你的代码中引入：

```c
#include <ddaq.h>
#include <ddaq_topics.h>
```

`ddaq_topics.h` 提供消息结构体（`struct example_s`）、topic id 枚举（`DDAQ_ID(example)`）以及 `ddaq_topics[]` 元数据表。

## 6. 用法

### 6.1 发布者

```c
struct example_s msg;

msg.timestamp = rt_tick_get();
msg.value = 42;
ddaq_publish(DDAQ_ID(example), &msg, sizeof(msg));
```

### 6.2 订阅者（阻塞、零拷贝）

```c
rt_int32_t h = ddaq_subscribe(DDAQ_ID(example), DDAQ_MODE_LATEST);
struct ddaq_block blk;

while (1)
{
    ddaq_wait(h, RT_WAITING_FOREVER);              /* 异步：阻塞直到新样本 */
    if (ddaq_borrow(h, &blk) == RT_EOK)            /* 零拷贝读取 */
    {
        process(blk.data, blk.len);              /* 原地读取 ... */
        ddaq_release(h, &blk);                     /* ... 然后释放 */
    }
}
```

如需按序消费每条已提交消息（如无损采集），改用 `DDAQ_MODE_QUEUE`。

### 6.3 订阅者（回调）

```c
static void on_data(void *arg) { ... }           /* 在发布者上下文执行 */

ddaq_set_update_callback(h, on_data, RT_NULL);
```

### 6.4 采集线程模板

```c
rt_device_t dev = rt_device_find("adc_ads128x");  /* 先打开它 */
rt_device_open(dev, RT_DEVICE_OFLAG_RDONLY);

ddaq_acq_start("adc_ads128x", DDAQ_ID(example), 100);  /* 100 ms 间隔 */
...
ddaq_acq_stop();
```

### 6.5 选择订阅模式

| 模式 | 语义 | 适用 |
| ---- | ---- | ---- |
| `DDAQ_MODE_LATEST` | 黑板式：总是返回最新已提交帧，旧帧可能被跳过 | 状态/显示刷新、控制回路、"最新值优先" |
| `DDAQ_MODE_QUEUE` | 有序：逐条消费已提交帧，受环深度限制 | 无损采集、数据记录、后处理 |

### 6.6 多源组采集（ddaq_group）

> **已废弃**：本模块已被 [DeanAcq](https://github.com/dean-lan/DeanAcq) 包中的虚拟采集设备（dacq）取代，后者提供相同的聚合能力、每源采样率处理、设备所有权以及 DeanDAQ 适配器。保留仅用于兼容，新设计请使用 DeanAcq。

## 7. 内存配置

所有消息块来自三个静态按大小分级的池（数据路径无运行时 malloc）。按 topic 的 `max_size` 配置池大小，按总发布速率与在途 borrow 块数配置池数量：

```kconfig
DDAQ_POOL0_SIZE = 64     DDAQ_POOL0_COUNT = 8    /* 小负载高频 topic */
DDAQ_POOL1_SIZE = 256    DDAQ_POOL1_COUNT = 4    /* 中等消息            */
DDAQ_POOL2_SIZE = 1024   DDAQ_POOL2_COUNT = 2    /* 大负载低频帧        */
```

稳态经验法则：`池块数 >= 订阅者数 + 1`，使每个订阅者都能持有 borrow 块的同时环仍可写入。

## 8. msh 命令

```
msh > ddaq_list                    # 列出已注册 topic
msh > ddaq_listener example 1      # 订阅并转储消息（1 Hz，最多 20 条）
msh > ddaq_acq adc_ads128x example 100   # 采集线程模板
msh > ddaq_acq stop
msh > ddaq_sample                  # 内置发布/订阅演示
```

*示例输出*：

```
msh > ddaq_list
topic            max_size queue
example          8        1

msh > ddaq_listener example 1
ddaq: listening example (max 8 B, 1 Hz), 20 samples max
[00] len=8: 5C 02 00 00 2A 00 00 00
[01] len=8: 5D 02 00 00 2B 00 00 00
```

## 9. 文件布局

```
DeanDAQ/
├── include/
│   ├── ddaq.h           # 公共 API（总线核心 + 采集模板）
│   ├── ddaq_group.h     # 多源组采集 API（已废弃）
│   └── ddaq_topics.h    # 生成：结构体、topic id 枚举、元数据表
├── src/
│   ├── ddaq.c           # 总线核心实现
│   ├── ddaq_acq.c       # 采集线程模板
│   ├── ddaq_group.c     # 多源组采集（已废弃）
│   └── ddaq_cmd.c       # msh 调试命令
├── msg/
│   └── example.msg         # 示例消息定义
├── tools/
│   └── ddaq_gen.py      # .msg -> ddaq_topics.h 代码生成器
├── examples/
│   └── ddaq_sample.c
├── Kconfig
├── SConscript
└── README.md
```

## 10. 注意事项

- **零拷贝契约**：borrow 得到的 `struct ddaq_block` 必须配对 `ddaq_release()`；切勿在阻塞操作期间持有 borrow 块，切勿重复 release。
- **QUEUE 模式**按序消费但受环深度限制；环回绕时最旧未读消息被跳过（慢 QUEUE 消费者先丢最旧数据）。
- **ISR 安全**：发布无 malloc 且锁开销极小，适合数据就绪 ISR（如 ADS128x 的 DRDY 中断）。`ddaq_set_update_callback()` 回调在发布者上下文执行，应保持简短或移交线程。
- 采集模板使用轮询读取；对中断/FIFO 驱动的采集，请直接从传感器 ISR/线程调用 `ddaq_publish()`。

## 11. 联系与致谢

- 维护者：[dean-lan](https://github.com/dean-lan)
- 灵感来自 PX4 uORB 与 [esp-uorb](https://gitee.com/yihua-wang/esp-uorb) 移植。
