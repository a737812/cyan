# Changelog

## v1.1.0

性能与完备性更新：

### 语言修正
- **完整 64 位整数常量**：`int` 字面量不再截断为 32 位（`5000000000`、`0xFFFFFFFFFFFFFFFF`、
  `9223372036854775807`、`0x8000000000000000` 等在三后端结果一致），全局初始化与 `switch case`
  标签同样支持；十进制字面量溢出在编译期报 `integer literal out of range`，十六进制超过 64 位报错。
- 新增 `tests/cases/int64_literals.cy` 覆盖上述场景（共 41 项测试）。

### 性能
- 解释器：每次函数调用的局部槽位只清零声明数量（原来清零全部 256 槽），递归调用约快 2.4×。
- JIT：x86_64 后端内联整数除/模的快速路径（不再每次调用 C helper，除零/`-1` 溢出仍走 helper 保持 trap 语义），
  内联数组读写的边界检查快速路径（越界/空指针仍走 helper trap）；每帧只清零声明数量的局部槽位。
- AOT：默认优化级别 `-O2` → `-O3`（可用 `CYAN_AOT_OPT` 覆盖）。
- 新增 `benchmarks/`（`fib`、`loop`、`array`、`str`）与 `benchmarks/run.sh`，结果见 `benchmarks/RESULTS.md`。

### 命名
- 清理最后残留的旧名（注释中的 `avm` / `.abc`）；`make` 与 `make install` 现在同时提供短名 `cvm`
  （指向 `cyanvm` 的符号链接），文档统一以 `cyanvm`（`cvm`）表述。

## v1.0.2

### 修复
- **深表达式在三后端一致**：解释器与 x86_64/AArch64 JIT 的表达式栈不再固定 1024 槽。
  - 解释器每层调用帧的求值栈按需 `realloc` 增长，上限 65536 槽；
  - JIT 在字节码验证阶段计算每个函数的最大栈深，按栈深为每层调用帧分配求值栈；
  - 编译器在递归下降解析器中加表达式嵌套上限 **4096 层**，超过时给出干净诊断
    `expression nesting too deep (max 4096)`（此前约 10000 层会触发 cyanc 自身段错误）。
  - 现在 `1+(1+(...))` 这类 1030+ 层右嵌套表达式在解释器、JIT、AOT 上都能正确求值，
    不再出现「AOT 能算、VM 报 `invalid bytecode`（退出码 70）」。
- 新增回归用例 `tests/cases/deep_expr_right.cy`（1200 层右嵌套）与
  `tests/errors/nesting_too_deep.cy`（4100 层，期望编译期诊断）；全部 40 项测试通过（x86_64 + aarch64/QEMU）。

### ⚠ 兼容性说明（v1.0.1 起的破坏性变更）

v1.0.1 把数组越界从「静默读 0 / 写忽略」改成了 runtime trap（stderr `cyan: runtime error: array index out of bounds`，
退出码 70）。**Aether OS 现存的 `.a` 程序如果存在越界访问，升级后会从“静默得到错值”变成“当场终止”**，
移植/重新编译前请检查下标边界（`0 <= i < arr_len(a)`）。同类由静默错值改为 trap 的还有：
除零 / 取模零、递归超过 2000 帧、负长度数组、>256 MiB 文件读取；`const` 赋值改为编译错误；
`string` 改为共享可变缓冲区（`a = b; a += "x"` 会同时改 `b`，需要独立副本用 `str_copy`）。
完整的逐项对照与迁移建议见 [`docs/language.md` §12](docs/language.md#12-从-aether-c--v100-迁移破坏性变更)。

## v1.0.1

稳定性与运行时语义修复（依据对解释器 / JIT / AOT 的交叉实测）：

### 崩溃级修复
- 递归栈溢出：解释器与 JIT 的 10 KiB 栈帧改为按深度分配的堆池，递归上限 2000 真正可达（原来 786 层就 SIGSEGV）
- AOT：按数据流分析得到每个函数的精确操作数栈深度（不再固定 `st[512]`，深嵌套表达式不再 stack smashing）；
  为每个函数生成递归计数包装，超过上限干净 trap 而不是段错误；上限按最坏帧大小自动适配 C 栈
- `INT64_MIN / -1` 与 `INT64_MIN % -1`：三后端一致（回绕为 `INT64_MIN` / 0），解释器不再 SIGFPE

### 运行时语义
- 新增 runtime trap（stderr `cyan: runtime error: ...`，退出码 70）：除零、取模零、数组越界（读/写）、
  递归过深、负长度数组、>256 MiB 文件读取；三后端行为一致
- `string` 改为共享可变缓冲区句柄：`+=` / `str_append` 原地追加（摊还 O(1)，20000 次拼接约 3 ms / 5 MB，
  原来 40000 次约 2.4 s / 782 MB），`+` 新建字符串，新增 `str_copy`；`s += s` 自追加安全
- `const` 真正生效：赋值 / 复合赋值 / `++` / `--` 编译报错
- 函数支持数组形参 `int a[]` / `int a[N]`、`string a[]` 与 `f(void)`
- 新增 `eof()` 区分 `read_line()` 的 EOF 与空行；新增 `file_exists(path)`；`file_read` 上限提高到 256 MiB
- AOT 默认优化级别 `-O1` → `-O2`（可用 `CYAN_AOT_OPT` 覆盖）

### 测试
- 新增 array_params / str_alias / eof / fileio / corner / deep_expr(700 层嵌套) / deep_rec(1990 层递归) 用例
- 新增 tests/traps（5 个用例，要求解释器 / JIT / AOT 都以退出码 70 + 相同错误信息失败）
- 新增 const 赋值诊断用例；全部 38 项在 x86_64 与 aarch64(QEMU) 上通过

## v1.0.0

首个独立版本（由 Aether Linux 2.8.0 的 Aether-C / AetherRT 运行时独立而来）。

### 语言

- 类型：`int`（64 位）、`bool`、`string`、`strings`（字符串数组）、`int a[N]`、`string a[N]`、`void`、`const`
- 语句：`if/else`、`while`、`for`、`do..while`、`switch/case/default`（贯穿 + 重复 case 检测）、
  `break`/`continue`、`return`
- 表达式：完整 C 优先级、短路 `&&`/`||`、三元 `?:`、复合赋值（10 种）、前后缀 `++`/`--`、
  字符字面量（含 `\xHH`）、十六进制字面量、字符串 `+` / `+=` / `==` / `!=`
- 预处理器：`#include`、`#define`、`#undef`、`#error`、`#pragma`，支持 `cyanc -E`
- 诊断：带原始文件与行号的 `path:line: error: ...`（包含 `#include` 展开的代码）
- 内建函数：35 个（字符串处理、整数数学、文件、环境变量、命令行参数、时间/随机、输入输出）
- 修复：嵌套 `for` 循环步进表达式互相覆盖的编译器缺陷

### 工具链

- `cyanc`（编译器）、`cyanvm`（解释器 + x86_64/AArch64 JIT）、`cyanaot`（AOT → C → 原生 ELF）、
  `cyanas`（字节码汇编器）
- 字节码格式更名 **CYB v1**（魔数 `CYAN`），加载器做完整边界校验
- `cyanaot` 内嵌运行时源码，单个二进制即可完成 AOT，无需安装运行时文件
- `cyanvm --dis` 反汇编、`--version`、`CYAN_JIT=0` / `CYAN_JIT_DUMP=1`

### 测试与 CI

- 14 个语言用例在解释器 / JIT / AOT 三个后端逐字节比对 + 7 个诊断用例 + 汇编用例 + 加载器健壮性用例
- GitHub Actions：x86_64 构建测试（gcc + clang），aarch64 交叉编译 + QEMU 测试（覆盖 ARM64 JIT），
  tag 触发发布 Linux x86_64 / aarch64 二进制包
