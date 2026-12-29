# Win98 到 iPad 的性能排查

[测试记录](TEST-RESULTS.md) · [复测命令](README.md#图形性能测试) · [真机调试](DEVICE.md)

目标是从运行层减少所有程序都会遇到的开销。优化条件只依赖调用参数、数据格式和资源状态。这里的开源项目用于核对设计，Neo98 继续使用自己的 Win98 接口和 Metal 后端。

## 先看哪一段

| 现象 | 先验证 | 确认后再做 |
| --- | --- | --- |
| 打开系统慢，第二次快 | 分开计时挂载、注册表日志恢复、出现桌面、启动项就绪 | 给重复查找建内存索引，减少启动过程重复的字体查询 |
| 窗口反应慢、滚动不均匀 | 对齐输入到达、Windows 消息分派、图形完成和 Flutter 通知时间 | 处理调度超时或过多的显示队列积压 |
| 2D 图像越大越慢 | 对照普通复制、带源色键的复制、缩放、翻页和软件屏幕转换 | 对常见行宽走向量路径，或在可证明画面没变时跳过处理 |
| 3D 小物体越多越慢 | 固定像素量，改变绘制次数、纹理、采样器、视口和常量 | 在当前 Metal 编码器内复用绑定，同一顶点缓冲只换偏移 |
| 从 3D 返回 2D 开始掉帧 | 固定写入大小，改变缓存纹理总数，记录回读和等待 | 局部查找受影响的纹理，区分实际数据冲突和无关等待 |
| 只在第一次看到新材质时卡 | 记录新管线的创建、首次使用时等待、纹理解码和上传 | 只预热可复现的高代价组合，限制缓存的内存占用 |

对照时固定系统副本、色深、内部分辨率、刷新率和驱动版本。先跑正常节奏，记录第 95、99 百分位的帧间隔和超过 50 ms 的次数，再解开限速定位瓶颈。进程 CPU、编码、GPU、回读和显示时间部分重叠。把这些数字相加会重复计时。模拟器、Mac 上的移动版核心、实体 iPad 要分开报告。

## 已落地的通用路径

1. [注册表](../src/registry.cpp)按父键和名字建立索引。保留原链表顺序和 Win98 代码页比较，分配失败回退到原查找。参考 [Wine 的子键查找](https://github.com/wine-mirror/wine/blob/master/server/registry.c#L263-L286)。[字体宽度](../src/gdi_truetype.cpp)按需向 Win98 自带驱动查询，缓存可安全重用的基础表。
2. [DirectDraw](../src/x86_ddhal.cpp) 的等大、无镜像、仅源色键路径可以一次处理多个像素。8 位比较调色板索引，16 和 32 位比较原存储值。裁剪后仍超出源区域、24 位、目标色键、镜像和缩放沿用通用实现。同一表面重叠时仍先读快照。参照 [cnc-ddraw 按像素格式区分透明复制](https://github.com/FunkyFr3sh/cnc-ddraw/blob/master/src/blt.c#L180-L319) 和 [SDL 的复制函数选择](https://github.com/libsdl-org/SDL/blob/main/src/video/SDL_blit_N.c#L3009-L3033)。
3. [Metal 编码](../tools/host_metal.mm)跟踪管线、深度模板、采样器、纹理、顶点缓冲和两个公共参数块。只跳过当前编码器里内容相同的设置。部分清除和 Glide 也会改写槽位，结束通道要清空记录。参考 [Flutter Impeller](https://github.com/flutter/flutter/blob/adc901062556672b4138e18a4dc62a4be8f4b3c2/engine/src/flutter/impeller/renderer/backend/metal/pass_bindings_cache_mtl.mm#L13-L117) 和 [Dolphin 的 Metal 状态管理](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoBackends/Metal/MTLStateTracker.mm#L675-L760)。
4. 给每张已上传纹理的源地址、各级 mip 和立方体各面建立反向索引。CPU 写入、GPU 回读或拷贝只查关联对象，释放内存时按区间清理。相同地址可能有多个使用者，句柄还需区分所属进程。[Dolphin](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/TextureCacheBase.cpp#L2444-L2464) 和 [PPSSPP](https://github.com/hrydgard/ppsspp/blob/master/GPU/Common/TextureCacheCommon.cpp#L475-L484) 也用地址缩小搜索范围。索引本身占内存，频繁创建销毁纹理的场景要同时观察更新成本。

## 仍值得验证的方案

### 1. 按资源同步 CPU 和 GPU

[Sync 和 WaitIdle](../tools/host_metal.mm) 有时需要等队列中最后一次提交。[DXVK](https://github.com/doitsujin/dxvk/blob/master/src/d3d9/d3d9_device.cpp#L4544-L4576) 根据映射方式和资源的读写情况判断是否等待。[SDL Metal](https://github.com/libsdl-org/SDL/blob/main/src/gpu/metal/SDL_gpu_metal.m#L1501-L1544) 可以轮换使用空闲纹理。

建议先统计颜色和深度回读、等待次数与时长，找出同一资源冲突占比。只读映射要等最后一次写入。CPU 覆写一块仍被 GPU 读取的内存时必须等待读取完成，或在允许丢弃全部旧内容时换用空闲存储。部分覆盖、仍有指针存活、跨表面别名都要保护原来的像素。轮换池要设字节上限。验证顺序为 Lock、GetDC、边画边采样、翻页、旋转和释放后立即重用地址。

### 2. 让软件画面只处理变化区域

当前[公共显示层](runtime/MetalDisplay.mm)已在 GPU 处理调色板和鼠标掩码。共享内存里的软件画面仍可能整帧运行着色器。可参考 [cnc-ddraw 分开跟踪像素和色表](https://github.com/FunkyFr3sh/cnc-ddraw/blob/master/src/render_d3d9.c#L578-L616)，让 GDI、DirectDraw 和 DOS 分别提供有效的更新区域。静态透明素材多次复用且能可靠识别改写时，再比较 [SDL 的透明段跳过](https://github.com/libsdl-org/SDL/blob/main/src/video/SDL_RLEaccel.c#L36-L56) 与直接向量复制。

必须覆盖鼠标的旧位置和新位置。轮换到较早的 IOSurface 时，要补齐它落后的全部区域。窗口尺寸变化、调色板变化、无法判断的直接内存写入或丢失历史时重画整帧。对照静止桌面、只移动鼠标、滚屏、纯调色板动画和全屏视频，检查残影、CPU 占用及内存带宽。

### 3. 把空闲等待对齐到下一个事件

[Windows 调度器](../src/x86_process_children.inc)已缩短定时 Sleep 和垂直同步等待。[移动版](runtime/Mobile.cpp)在空闲时以 6 ms 为等待上限，输入可通过条件变量提前唤醒。参考 [Wine 的事件超时计算](https://github.com/wine-mirror/wine/blob/master/server/fd.c#L784-L847)，把 USER 定时器、音频补充、网络就绪、下一次显示期限也纳入唤醒条件。先量每秒空唤醒次数、音频欠载和输入尾延迟。遇到未知等待源继续保留原上限。不得通过改变游戏时钟或全局跳帧换取数字提升。

### 4. 只预置可验证、可失效的执行数据

[iSH](https://github.com/ish-app/ish/blob/master/asbestos/asbestos.c#L157-L212)缓存执行块并连接常见跳转。[当前 Unicorn](https://github.com/unicorn-engine/unicorn/blob/8028ec436f2d9376525352dd38ed9ed6b9f6be10/qemu/accel/tcg/cpu-exec.c#L213-L298)已有进程内块查找和连接。[FEX 的磁盘缓存](https://github.com/FEX-Emu/FEX/blob/e2f973fe931e6dc2ce523795e51ca1ac3ca85816/FEXCore/Source/Interface/Core/DiskCache.cpp#L646-L686)在复用前核对客体字节，还要处理[重定位](https://github.com/FEX-Emu/FEX/blob/e2f973fe931e6dc2ce523795e51ca1ac3ca85816/FEXCore/Source/Interface/Core/DiskCache.cpp#L910-L958)。

移动端可以随签名应用预编译常见解释器操作，把 PE 模块中高频入口、导入信息和其他只读元数据作为可丢弃的本地缓存。键要包含模块内容、偏移、解释器版本和执行模式。地址重定位、权限变化、自改代码、缓存损坏和版本不匹配都应回到实时解码。带宿主指针的 TCI 数据不能原样跨进程复用。用系统挂载、应用首开、第二次启动和游戏稳定阶段分别测量，避免把编译时间当成全部执行时间。

## 读懂开发版数据

[开发版采样](runtime/MobileProfile.h)在诊断构建中启用。[统计脚本](ipad_demo.py)去掉初始阶段，保留原始累计计数和按呈现次数归一化的指标。旧日志缺少新字段时保持缺失。

| 字段 | 解释 |
| --- | --- |
| `submitted`、`draw_us` | 提交的绘制数量和进入 Metal 后端 Draw 的耗时 |
| `bind_requests`、`bind_changes`、`vertex_offsets` | 管线、深度模板、纹理和采样器的请求与实际设置次数，另计仅变更顶点偏移的次数 |
| `uniform_requested`、`uniform_written` | 两个公共参数块请求和实际传递的字节数，独立的程序着色器寄存器另计 |
| `texture_misses`、`source_checks`、`source_matches` | 已转换纹理缓存未命中、查找写入影响范围、匹配的纹理数。一次查找可匹配多张纹理 |
| `color_downloads`、`depth_downloads` | 颜色表面需要回写到独立客体内存的次数，以及深度回读次数 |
| `wait_us`、`depth_wait_us`、`display_wait_us` | 常规 WaitIdle、深度回读和同步显示各自的等待时间。同步显示发生在显示总耗时内 |

Mac 上的无窗口演示为了逐次核对输出会同步等待显示。iPad 上的 GPU 常驻帧通常异步通知 Flutter。比较两者时应同时核对 `resident`、`shared`、`copies` 和帧间隔。
