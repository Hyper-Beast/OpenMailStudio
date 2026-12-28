# 转换引擎

引擎源码与应用同步维护，位置为 [engine](../engine/README.md)。从项目根目录配置 CMake。根目录的 `tests/CMakeLists.txt` 统一注册应用及引擎测试。

可直接在 `engine/src` 和 `engine/include` 修改引擎，在同一提交中更新应用调用方和回归用例。独立项目的旧发行记录保留在原仓库。
