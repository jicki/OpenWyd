# 阶段 01：OpenWyd 7.69 可运行基线验证报告

**验证分支：** `feat/wydm-research-roadmap`
**验证日期：** 2026-12-11
**关联计划：** `docs/superpowers/plans/2026-12-11-openwyd-wydm-roadmap.md`

---

## 1. Task 1：Linux 无头服务端（`tmsrv` / `dbsrv`）ASan/UBSan 编译验证

### 1.1 编译环境
- **CMake**：`3.20.0`
- **构建器**：`/usr/local/bin/ninja`
- **编译器**：`g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`
- **构建参数**：`-G Ninja -DCMAKE_BUILD_TYPE=Debug -DOPENWYD_BUILD_SERVERS=ON -DOPENWYD_SANITIZE=ON`
- **关键编译选项**（来自 `Servidor/CMakeLists.txt`）：`-std=c++17 -finput-charset=UTF-8 -fexec-charset=WINDOWS-1252 -fsigned-char -fsanitize=address,undefined -fno-omit-frame-pointer`

### 1.2 实测发现与兼容修复（GCC 13）
- 官方 `docker/server.Dockerfile` 基于 `debian:bookworm`（GCC 12），本机 Ubuntu 24.04 为 **GCC 13.3**。
- GCC 13 对位于数组初始化列表内或 `else` 之前的 MSVC 专属 `#pragma region` / `#pragma endregion` 报错（`error: '#pragma' is not allowed here`、`error: 'else' without a previous 'if'`）。
- **最小修复**：对 `Servidor/Source/Code/` 下 15 个包含 `#pragma region`/`#pragma endregion` 的源文件（共 700 处）包裹 `#ifdef _MSC_VER ... #endif`，不影响 Visual Studio 代码折叠，零运行时/协议/结构体布局变化。

### 1.3 编译与链接结果
- `cmake` 配置退出码：`0`
- `cmake --build build/linux-asan --parallel`：退出码 `0`（`142/142` 目标全部完成，`layout_asserts.cpp` 全部 `static_assert` 通过）
- 产物与依赖检查：
  - `build/linux-asan/Servidor/dbsrv`：**15 MB**
  - `build/linux-asan/Servidor/tmsrv`：**46 MB**
  - `ldd` 未解析动态库数量：`0`
- 常见非阻塞编译警告摘要：
  - `cc1plus: warning: command-line option '-Wno-pointer-to-int-cast' is valid for C/ObjC but not for C++`（CMake 选项通用配置所致）
  - 少量历史代码 `-Wconversion-null` / `-Wpointer-arith`（如 `MessageBox(..., NULL)`、`sIndex == NULL`）
- `/build/` 已被 `.gitignore` 第 388 行忽略，不入库。
