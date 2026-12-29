# Win98 到 iPad 的性能排查

[测试记录](TEST-RESULTS.md) · [复测命令](README.md#图形性能测试) · [真机调试](DEVICE.md)

目标是从运行层减少所有程序都会遇到的开销。优化条件只依赖调用参数、数据格式和资源状态。这里的开源项目用于核对设计，Neo98 继续使用自己的 Win98 接口和 Metal 后端。

## 根据现有数据选择下一项

以下判断来自 M2 上的移动版核心。先在相同的客体场景中只改一个条件。实体 iPad 需要另测，并区分应用内部提交、Flutter 纹理通知和物理屏幕刷新。

1. **3D 游戏先看 x86 执行。** [Direct3D 7 示例](TEST-RESULTS.md#完整-direct3d-7-场景)的 6,282 个主线程样本中有 4,643 个停在解释器循环。减少约 81% 的 Metal 重复绑定后，完整场景吞吐量仍有升有降。下一轮先统计每次呈现执行的字节码组合和跳转，再用另一组 2D、3D 和桌面程序验证高频组合能否减少分派。用相同场景降低渲染分辨率，保持模型、绘制次数和节奏不变，检查 GPU 时间缩短后帧间隔是否也改善。
2. **Win98 分开测开机和日常响应。** [注册表索引](TEST-RESULTS.md#注册表子键查找)改善了进程首次启动，第二次启动没有同样的收益。对打开窗口、打字和滚屏，分别记录触摸到 Windows 收到消息、消息到首次重绘、重绘到显示通知的耗时。这样能判断应优先减少唤醒延迟、解释执行还是显示排队。
3. **2D 游戏先分清复制和显示。** [源色键测试](TEST-RESULTS.md#单项计时)中，16 位大图的透明复制用时从 153.11 降到 18.00 微秒，普通复制没有一致改善。对只更新少量精灵的场景，固定画面尺寸，逐步增加每帧改变的像素比例，比较局部与全屏更新的耗时和输出图像。另测只改调色板、只移动光标和连续整屏滚动。
4. **显卡桥接按实际冲突优化。** [只读纹理测试](TEST-RESULTS.md#只读纹理锁)已把 16 次上传降为 1 次。在会改写纹理的场景，同时记录实际改变和上传的字节数、解码时间与资源等待。只有前两者差距大时才优先做局部上传。若卡顿集中在同一资源的读写冲突，则优先验证按资源同步。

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

## TCI 执行实验

[UTM SE](https://github.com/utmapp/UTM) 也采用线程化解释器。这里的 TCTI 是基于 Neo98 当前 Unicorn 字节码的独立原型，线程化指连续跳转到预编译的处理程序，整个循环仍在同一线程执行。

[一键复测](README.md#tci-快速验证) · [结果与限制](TEST-RESULTS.md#tci-对照结果) · [变体生成器](tci_variants.py)

[字节码统计](tci_profile.py)记录动态执行次数。原有十条直接跳转会绕过主分派，这些跳转在命中处单独计数。分支、客户机内存访问、调用、退出和预算检查截断相邻序列。三元组表最多有 32,768 个槽，发生冲突而漏记的次数计入 `missing_triples`。二元组与三元组可能重叠，实际融合次数单独用带统计的融合版核对。

| 版本 | 改动 |
| --- | --- |
| `tci` | 当前发布路径，保留已有的寄存器、访存、预算和分派优化。 |
| `super` | 重定位结束后检查操作长度和寄存器依赖，匹配加载加立即数再零扩展、加法再零扩展、32 位立即数写入后存储。只标记首条指令，保留中间寄存器写回和后继入口。 |
| `tcti` | 直接线程化原型。把每个两字节操作头替换成相对预编译处理程序的有符号偏移，执行时直接跳转。十条原有的预测路径按偏移比较，字节码占用不增加。 |
| `combined` | 先匹配静态组合，再编码处理程序的偏移。 |

实验沿用已打补丁的移动核心。客户机内存访问、内存访问后的退出检查、辅助函数、异常 PC 和块跳转槽保持原有位置。所有处理程序都在构建时编译，运行时只更新数据。偏移仅在当前进程中有效，不能保存到系统包。处理程序间的相对偏移必须能用有符号 16 位表示。移动端 C 核心按 ARM64 和 -O2 编译。TUNED 构建时用 Xcode 的 size 检查解释器目标文件的整个代码段，超过 32,768 字节或无法核对时停止构建。保留运行时的逐条偏移检查。需要对照时仍可显式选择原版 TCI。

[短程序](tests/benchmark_tci_quick.cpp)在同一个 CPU 实例中依次执行。四个 REP 程序各预热 16 次传输，其他客体程序各预热 4,096 次迭代。只对一次 `Run` 计时，寄存器、零标志位和内存核对在计时区外。新增的 `imports` 单独测量宿主在 96 个分散的只读映射中向一页逐项写入地址的开销，每倍工作量写 1,024 次，不参加综合值计算。吞吐变化按同轮对照耗时除以候选耗时再减一。综合值先在每一轮对同组比值取几何平均，再跨轮取中位数。短程序侧重缓存命中后的执行，不含完整系统的冷启动、窗口绘制和显示等待。

### ARM64 常用操作

[实验实现](tci_arm64.py)保留 `combined` 的静态融合与处理程序相对偏移。在五个短程序中，R0 到 R3 加两个固定基址占显式和隐式寄存器访问的约 95.7%。这是短程序的分布，完整 Win98 和游戏要独立测量。

- 汇编版提前加载下一条带符号的偏移并计算目标地址，编译器负责最终间接跳转。对普通 64 位宿主加载、存储用 ARM64 内联汇编。客户机内存和异常路径仍走原 C 实现。
- 常驻版在准备字节码时匹配操作数、指令长度和寄存器依赖。预编译处理程序让 TCI 的 R0 到 R3 在常用路径占用 X22 到 X25。每次解释器调用都有独立的状态。进入通用处理程序时同步数组，回到分派前重新加载。原有直接跳转在通用处理程序之间沿用，已特化的目标通过独立入口执行。
- 各版本保留独立构建选项。TUNED 默认启用上述两项优化，与早期的线程化原型一样，仍受 16 位相对偏移范围限制。

### 批量内存操作与间接跳转

[四路对照](README.md#批量复制填充与间接跳转对照)以 `asm-regs` 为共同基线。所有版本保留静态融合、线程化、寄存器常驻、操作数特化与汇编分派。计数代码只编入独立的 macOS 诊断库，应用不包含计数器。

- [REP](runtime/tci_rep.h) 在 32 位地址模式下对正向 MOVSB、MOVSD、STOSB、STOSD 做批量处理。只使用已有的 [RAM 快速路径](runtime/tci_memory.h) 命中，不主动填充 TLB。每段同时受源页、目标页、剩余次数和执行预算限制。保留末尾一个元素给原指令，按省下的块入口次数扣减预算。跨页的单个元素、重叠区、特殊段、单步、钩子或受保护的映射沿用原路径。这样可在权限错误或预算停止时从正确的 EIP、ECX、ESI 和 EDI 继续执行。
- [间接跳转](tci_indirect.py) 只标记 Unicorn 原本要查找下一代码块的出口。用 Unicorn 现有跳转缓存检查目标地址、段基址、CPU 状态和有效性。缓存命中时从目标块的预算检查开始执行。指令页失效、缓存未命中、特殊执行请求或需要观察新边时交回原调度器。准备字节码时还可合并写回 EIP、可选的条件码操作和紧邻的间接出口。普通退出不参与合并。
- [边界测试](tests/tci_paths.cpp)覆盖故障恢复、非对齐跨页、重叠正反向复制、零次访问、读写钩子、指令计数、预算暂停、交替目标、客体改写代码及取消映射。计数版的 `lookups` 包含所有标记出口，可能含跨页跳转。计数包括预热，不能直接推算耗时。

### 桌面负载与访存

[实测流程](README.md#paths-与-tuned-实测)以 `PATHS` 为基线，保留原来的批量复制与填充、间接跳转、静态融合、ARM64 汇编分派、常驻寄存器和预算检查。新增实验仍只选择构建时编译的处理程序，不生成可执行代码。iOS 和 iPadOS 应用默认使用 TUNED。

1. [独立计数版](tci_hot_profile.py)在准备字节码时把相对偏移对应到实际处理程序，记录相邻执行次数、预测跳转和访存命中。旧的融合及操作数特化均按执行后的形式统计。另用 [macOS 主线程采样](sample_tci_desktop.py)按完整调用栈区分映射提交、翻译与解释执行，去掉含 `usleep`、`nanosleep` 和 `kevent_id` 的栈。两项诊断都不参与速度比较。
2. `RAM` 处理两类开销。加载器逐项填写只读页上的导入地址时，Unicorn 会反复临时切换写权限。[映射更新](tci_tuned.py)仅在普通整页 RAM 的区间、区域及派发条目完全匹配时原地同步只读标记。保留事务提交、映射代次与地址转换缓存失效。拆分、替换或不匹配时仍走原路径。另将 [21 种常用访存组合](tci_ram.py)的宽度与寄存器选择提前到字节码准备阶段。[命中判断](runtime/tci_ram_fast.h)逐次核对地址转换、有效页、映射代次和当前读写权限。跨页、钩子、快照或未命中交给原处理程序，保留访存后的退出检查。
3. `FUSION` 新增五类[静态组合](tci_tuned.py)，包括加载后零扩展、临时槽恢复后写回、立即数写回以及两种减法后零扩展。只有实际编码长度、寄存器依赖及边界匹配时才合并，不跨过分支、客体访存或预算检查。`TUNED` 同时使用两项优化。四版都可通过 Xcode 的 `NEO98_TCI_VARIANT` 独立选择。

[权限回归](tests/tci_paths.cpp)检查每次加载器写入后客体仍能读取新值、受保护页仍拒绝写入且故障位置正确。中间页先单独改为可写，再取消并重新建立只读映射，确认两侧页不受影响。

### 程序初始化时的内存释放

在 [RetroZilla 首开采样](TEST-RESULTS.md#retrozilla-首开分析)中，原来的 `HeapFree` 路径会撤销已提交的堆页。删除一段普通 RAM 后，Unicorn 会重新遍历所有内存区域，按地址插入每个范围，重新生成完整的派发表。频繁释放小段内存会反复搬移相同的数据。

- [TUNED 和 RAM](tci_tuned.py) 对完整、独立的普通 RAM 映射做局部删除。先检查剩余区域是否有重叠、原区间是否完全匹配，以及目标段和尾段的每个页索引。检查通过后清空已删除的页索引，把尾段移入空位并更新其索引，再从有序区间表中删除原范围。保留真正的释放、翻译块失效、事务提交、映射代次递增和 TLB 刷新。快照、分层覆盖、需要区域差异通知的监听器、子页、长度达到 512 页的区段以及任何不匹配情况都回退到完整重建。
- [移动端 TCI](dependencies.py) 在翻译一段 x86 代码后，按虚拟页号定位主 TLB 的写标记。仅优化页对齐、长度覆盖一至两页的情况，仍检查所有 MMU 模式和全部备用槽。物理地址别名、非对齐请求和大范围操作保留原遍历。

[区域复用测试](tests/test_cpu_regions.cpp)检查整段撤销后读失败、相邻页和移动尾段、重新分配后清零、跨 2 MiB 边界与重新取指。[写标记对照](tests/test_tci_code_tlb.py)对 14,336 组输入比较上游遍历和按页定位后的全部标签位。两项优化均不选择特定的应用程序，不改变客体的时钟和文件。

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

### 5. 从只读锁复用扩展到局部纹理上传

旧版 [DirectDraw 驱动](../src/x86_ddhal.cpp)会把 [DDLOCK_READONLY](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-lock) 传给同步逻辑，但 `HalLock` 和 `HalUnlock` 都会增加表面版本号。[Metal 纹理缓存](../tools/host_metal.mm)检查版本号，未命中时会重新分配并上传普通二维纹理及其多级图像。移动版现对单次配对、标志明确的离屏纹理只读锁保留版本号。下一步应统计各类可写锁的实际上传字节和转换时间。

[DXVK 的修改区域](https://github.com/doitsujin/dxvk/blob/master/src/d3d9/d3d9_common_texture.h#L403-L437)按层合并，可在[解锁后决定上传范围](https://github.com/doitsujin/dxvk/blob/master/src/d3d9/d3d9_device.cpp#L4824-L4869)。Win98 可优先从 Lock、Blt、TexBlt 已知的矩形入手。[AddDirtyRect](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/ns-d3dhal-_d3dhal_dp2adddirtyrect) 限于 DirectX 8.1 及以后版本，当前 DP2 解析器只核对其长度。旧版 DirectDraw 和 Direct3D 不能依赖它。

只读锁仍需看到 GPU 完整写入的结果。可写锁、无法配对的解锁、共享源地址及 GDI 访问要保守处理。复用像素还要求目标资源已有正确的旧像素且 GPU 不再使用它。调色板和色键改变、多级纹理、压缩块对齐、跨面写入或更新历史缺失时，先保留原路径。

### 6. 先量跨架构调用成本，再决定是否把命令交给第二个线程

Neo98 的 [DrawPrimitives2](../src/x86_ddhal.cpp) 已经接收成批命令。应分开统计进入驱动的次数、每批指令数、顶点和索引传递的字节、参数解码时间和 Metal 提交时间。若相同接口的大量小调用或反复转换占主导，可参考 [FEX 的宿主调用封装](https://github.com/FEX-Emu/FEX/blob/main/ThunkLibs/README.md)，在公共接口一次完成转换，合并同一批内重复的参数处理。

只有当编码成本明显，而且 CPU 有可并行执行的工作时，才试验 [DXVK 的有界命令队列](https://github.com/doitsujin/dxvk/blob/master/src/dxvk/dxvk_cs.cpp#L112-L128)。当前顶点、索引和命令数据可能指向下一次调用就要复用的内存。异步提交须保证其生命周期，保留原有顺序、回读、回调和出错行为，计入队列新增的拷贝、内存和输入延迟。对每帧只有少量绘制或频繁读回的程序，保留同步提交作为对照。

### 7. 用代表性工作负载指导解释器编译

[CPython](https://github.com/python/cpython/blob/main/Makefile.pre.in#L814-L836) 在构建中执行训练任务，再按采集结果重新编译。可用 [Clang 的 PGO](https://clang.llvm.org/docs/UsersManual.html#profile-guided-optimization) 对 Neo98 的 TCI 解释器进行相同试验。这只调整应用自带的 ARM64 函数，不需要分发 Windows 文件或把翻译过的机器码写入系统盘。

选择开机、GDI、输入、2D 和 3D 等多类代表性工作负载。一部分用于训练，留出独立的验证程序。分别比较每单位工作消耗的线程 CPU 时间、运行时间、卡顿次数和包大小。在不同程序上方向不一致时，维持默认构建。记录工具链和源码版本，版本变化后重建训练数据。

[第一轮训练](TEST-RESULTS.md#解释器的编译器反馈优化试验)改善了两个独立循环的中位速度，留出的 Direct3D 场景没有稳定改善。默认构建保持原样。

## 读懂开发版数据

[开发版采样](../mobile/runtime/MobileProfile.h)在诊断构建中启用。[统计脚本](ipad_demo.py)去掉初始阶段，保留原始累计计数和按呈现次数归一化的指标。旧日志缺少新字段时保持缺失。

| 字段 | 解释 |
| --- | --- |
| `submitted`、`draw_us` | 提交的绘制数量和进入 Metal 后端 Draw 的耗时 |
| `bind_requests`、`bind_changes`、`vertex_offsets` | 管线、深度模板、纹理和采样器的请求与实际设置次数，另计仅变更顶点偏移的次数 |
| `uniform_requested`、`uniform_written` | 两个公共参数块请求和实际传递的字节数，独立的程序着色器寄存器另计 |
| `texture_misses`、`source_checks`、`source_matches` | 已转换纹理缓存未命中、查找写入影响范围、匹配的纹理数。一次查找可匹配多张纹理 |
| `color_downloads`、`depth_downloads` | 颜色表面需要回写到独立客体内存的次数，以及深度回读次数 |
| `wait_us`、`depth_wait_us`、`display_wait_us` | 常规 WaitIdle、深度回读和同步显示各自的等待时间。同步显示发生在显示总耗时内 |

Mac 上的无窗口演示为了逐次核对输出会同步等待显示。iPad 上的 GPU 常驻帧通常异步通知 Flutter。比较两者时应同时核对 `resident`、`shared`、`copies` 和帧间隔。
