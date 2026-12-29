# OpenMailStudio 转换引擎

本目录是主程序的组成部分。源码基线来自 [OST2PST](https://github.com/Hyper-Beast/OST2PST) 的主线提交 [`3ba505c`](https://github.com/Hyper-Beast/OST2PST/tree/3ba505ccd7a192b95ffd2fb1c51531a314482d7c)，引擎代码对应 `v1.3.0.0`。独立版本记录保留在原仓库。

在项目根目录按 [OpenMailStudio 构建说明](../README.md#build-and-test)编译。引擎的 [CMake 配置](CMakeLists.txt)只构建静态库，应用通过 `OpenMailStudio::Converter` 链接转换入口。应用入口、窗口资源和发行版本由根项目管理。

对外接口位于 [include/openmailstudio](include/openmailstudio)，实现位于 [src](src)。修改接口时同步更新应用调用方和回归用例。根目录的 [tests/CMakeLists.txt](../tests/CMakeLists.txt) 统一注册应用和引擎测试。模块依赖与测试步骤见[开发说明](../DEVELOPMENT.md)。

自有引擎代码使用 **GPL-3.0-only**，见根目录的 [LICENSE](../LICENSE)。[第三方声明](../THIRD_PARTY_NOTICES.txt) 汇总了参考资料、示例和可选验证工具的署名及许可，相关许可全文见 [licenses](../licenses)。
