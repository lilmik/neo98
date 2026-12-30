# A14 前台低亮度测试

本指南用于在同一台 A14 设备上复测浏览器前台负载和 DEMO3D。使用已安装的匹配签名设备测试版，该测试版以 `NEO98_DEVICE_TESTS=YES` 构建。正式版默认不含测试入口。`DEVICE`、`APP`、`MACHINE` 都填写本机值，勿把设备标识或私有路径写入报告或提交。

## 浏览器能耗样本

先设本机变量。`MACHINE` 是设备上 Windows 系统的 UUID。

```sh
DEVICE='本机设备标识'
APP='/本机路径/Neo98.app'
MACHINE='本机 Windows 系统 UUID'
OUT="$PWD/energy-browser-01"
```

每次新跑都使用此前不存在的 `OUT` 目录。

```sh
python3 ios/ipad_browser.py --device "$DEVICE" --app "$APP" --machine "$MACHINE" --out "$OUT" --energy --dim --local-page
```

`--energy` 采集桌面空闲、鼠标移动、主页和浏览器本地页阶段。`--dim` 将亮度暂降到最高 4%，并在测量完成后保持低亮度，方便连续配对。`--local-page` 加入离线 JS、布局和滚动检查。

若主机等待报告超时，沿用同一 `OUT` 执行 `--collect`，读取 `run.txt` 所指的同一次运行。

```sh
python3 ios/ipad_browser.py --device "$DEVICE" --app "$APP" --machine "$MACHINE" --out "$OUT" --energy --dim --local-page --collect
```

显示器仍低亮时，用同一个 `OUT` 请求恢复原亮度。Mac 脚本等待并核对设备回执。

```sh
python3 ios/ipad_browser.py --device "$DEVICE" --app "$APP" --machine "$MACHINE" --out "$OUT" --release
```

必须先完成 `--release`，再覆盖安装或开始会替换应用的操作。浏览器报告完成后，设备最多继续保持低亮 900 秒等待后续测量。热状态达到 serious/critical，或未充电电量低于 15% 时会提前结束保持。恢复回执超时或校验失败时，先确认设备亮度再继续。

## DEMO3D

使用独立测试副本和新输出目录。`--paced` 保留来宾 vsync 与正常帧时钟。设备端在 DEMO3D 结束或中断时立即恢复原亮度，Mac 脚本核对恢复回执。

```sh
OUT="$PWD/energy-demo-01"
python3 ios/ipad_demo.py --device "$DEVICE" --app "$APP" --machine "$MACHINE" --out "$OUT" --paced --dim
```

如果演示尚未结束，等它完成后针对同一个 `OUT` 使用 `--collect`，并保留相同模式参数。

```sh
python3 ios/ipad_demo.py --device "$DEVICE" --app "$APP" --machine "$MACHINE" --out "$OUT" --paced --dim --collect
```

`--flutter-texture` 和浏览器 `--plane-pool` 仅用于 QA 渲染路径诊断，不代表默认生产配置。单独标注结果，勿混入基线配对。

## 配对与读数

比较器参数按 `BASE NEW` 相邻成对排列。每对先基线目录、再新版本目录。

```sh
python3 ios/compare_energy.py "$PWD/base-01" "$PWD/new-01" "$PWD/base-02" "$PWD/new-02"
```

采集时固定同一实体设备、同一 Windows 系统、同一供电状态和屏幕分辨率。配对还需相同机型、系统版本、显示尺寸、本地页校验值与电源模式。关闭低电量模式，保持环境稳定，避免提示框和后台活动。最好保持电池供电且电量充足，充电状态的电池变化不能推算设备功耗。报告含 CPU 时间占比、启动时间、调度循环、画面拷贝、缓冲分配失败次数，以及帧数和电池、电源、热状态样本，不直接测量瓦特或电池能量。

输出中的 `change_pct` 先按同一对内的（基准值 − 新值）÷ 基准值计算，再取各对中位数。正值表示指标下降，零基准省略百分比。保留整个 6 秒的 `idle.cpu_pct`。可选的 `idle.steady_cpu_pct` 从空闲满两秒后的第一个 tick 算起，至少剩两秒才报告。只要有一轮缺少有效窗口，配对结果便省略该辅助指标。

测试版 2211 起，`boot_stages_ms` 以原启动计时起点为零点，分别记录会话启动返回、工作线程首次报告任务栏、首次捕获 Progman 的尝试及其完成回调、主线程首次收到任务栏和 Progman 帧。保留原来的 `boot_ms` 判据，捕获回调本身可能要求重试。

热状态是系统档位，0 为 nominal、1 为 fair、2 为 serious、3 为 critical，并非温度度数。样本到 2 或以上会被拒绝。交付帧计时反映应用交付节奏，不等于屏幕实际显示帧率。`result.json`、`summary.json` 和配套图像/CSV 保存在每次独立的输出目录中。

接口依据：[ipad_browser.py](ipad_browser.py)、[ipad_demo.py](ipad_demo.py)、[compare_energy.py](compare_energy.py)、[SimulatorTrial.swift](Neo98/SimulatorTrial.swift)。
