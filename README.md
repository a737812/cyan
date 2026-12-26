# Cyan

**Cyan** 是一个自包含、零依赖、速度优先的系统级编程语言：语法是精炼的 C 子集（并做了大量现代化补全），
编译成紧凑的 **Cyan 字节码（`.cyb`）**，由三种后端执行：

- `cyanvm`（短名 **`cvm`**，安装时自动建符号链接）— 栈式字节码虚拟机，内含 **x86_64 / AArch64 机器码 JIT**（进程内直接生成原生代码）
- `cyanaot` — 提前编译（AOT）：`.cyb` → C → 本机 ELF 可执行文件（内置运行时，单个二进制即可工作）
- `cyanc` — 编译器：`.cy` → `.cyb`（内建预处理器）
- `cyanas` — 字节码汇编器：`.cya` → `.cyb`
- `cypm` — 在线包管理器；`cyanfmt` / `cyanlint` / `cyanrepl` / `cyanlsp` — 格式化、静态检查、REPL、语言服务器

> Cyan 的前身是 Aether Linux 的 Aether-C 运行时（AetherRT）。现已独立成库、独立维护、独立发版，
> 目标是把这门语言打磨成「小而全、快而稳」的最强 C 子集语言。

```
$ cyanc hello.cy -o hello.cyb
$ cyanvm hello.cyb
Hello, Cyan!
```

## 特性

- **极简工具链**：只有 C 编译器 + `make`，没有外部依赖（连 AOT 运行时都内嵌在 `cyanaot` 里）
- **三种执行后端一致性**：解释器 / JIT / AOT 由同一套测试逐字节比对输出（含 trap 行为与退出码）
- **确定的失败语义**：除零、取模零、数组越界、递归过深统一为 `cyan: runtime error: ...` + 退出码 70，
  三后端一致；递归上限 2000 帧，帧放在堆上，不会栈溢出段错误
- **完整 64 位整数**：所有 `int` 运算为 64 位，整数字面量（十进制/十六进制）支持完整 64 位范围，
  不会截断为 32 位；`const` 强制只读
- **完整的数据模型**：`int`（64 位）、`string`（共享可变缓冲区，`+=` 原地追加摊还 O(1)、`+` 新建、`str_copy` 独立副本）、
  `strings`（字符串数组）、`int a[N]`、`bool`、`const`（强制只读），全局变量与数组，C 风格数组形参 `int a[]`
- **结构体数组与 `list` 字段**：`P arr[4];` 元素自动构造、`arr[i].f` 读写；结构体 `list` 字段自动初始化空表；`P b = a;` 赋值按值复制（不再是别名）
- **图形界面 `gui_*`**：完整的单窗口即时模式 GUI API——窗口管理（`open/close/poll/width/height/set_title/set_size/fullscreen/resized/focused/focus_gained/focus_lost/alert`）、绘制（`clear/pixel/rect/rect_line/line/circle/circle_line/ellipse/ellipse_line/triangle/text/text_ex/text_width/text_height/flush`）、输入（鼠标坐标/按键/释放/滚轮，键盘字符/按下/按住与方向键/功能键编码），UTF-8/中文文本渲染（X11 Xft + fontconfig、Windows TextOutW、macOS NSString）、系统剪贴板（`clipboard_set/get`）与基础控件（`button/checkbox/slider/input`）；Linux/BSD/Android X11、Windows Win32 GDI、macOS Cocoa 动态运行时，无需系统头文件，无显示时安全返回 0/空串
- **FFI（C ABI 动态调用）**：`ffi_open`/`ffi_sym`/`ffi_call`/`ffi_call_i32`/`ffi_to_cstr`/`ffi_from_cstr`/`ffi_free`/`ffi_err` —— dlopen 任意共享库，最多 6 个整数/指针实参的 C 函数调用；失败走可恢复错误
- **语言完备性**：`enum`、`const int` 常量折叠（数组大小/全局初始化/`enum` 值）、数组初始化器（`int a[N]={…}` / `a[]={…}`，支持 int/string/double/struct）、`format`（printf 风格，含标志/宽度/精度如 `%.2f` `%-10s` `%05d` `%*d`）、按值嵌套结构体（`a.b.c`）、`static` 局部变量、字符串下标读写 `s[i]=c`、`double` 数组、全局结构体数组、嵌套命名空间与限定全局变量赋值、未使用变量警告
- **FFI 扩展**：`ffi_invoke` / `ffi_invoke_d` 支持混合 int/指针/string/double 实参（≤6 GP + 8 FP 寄存器）、`double` 返回值和可变参数函数（printf 类）
- **多返回值与 `_Generic`**：`(int, int) f(...)` + `return (a, b);` + `q, r = f();` 解构；C11 风格 `_Generic(expr, int: ..., double: ..., default: ...)` 静态类型分发
- **可变参数与嵌套函数**：`int f(int n, ...)` + `va_start/va_arg/va_end`（或 `va_count()/va_arg(i)`）；函数体内定义嵌套函数（可递归，自动捕获外层局部变量）
- **C 兼容层**：`typedef`（基础类型/结构体/匿名结构体/指针）、`struct Node;` 前向声明与指针自引用结构体、`union`（字段共享槽位）、`goto`/标签、`char` 与 `short/long/unsigned/signed`、`inline`、空指针 `0` 赋值与比较
- **函数指针**：`int (*fp)(int, int)` / `double (*f)(double)` 声明（局部、全局、参数、`static`），函数名或 `&fn` 赋值，`fp(a, b)` 间接调用（`OP_CALLI`），三后端一致
- **内建 `map`**：字符串键 → 整数哈希表，`map_new/set/get/has/del/len/keys/clear`，GC 自动管理
- **导出共享库**：`cyanaot --lib -o libx.so --header x.h` 生成 `.so` 与 C 头文件（`int64_t cyan_<name>(...)`）；`--target` 交叉编译、`-g` DWARF 行号
- **工具链**：`cyanfmt`（格式化）、`cyanlint`（静态检查）、`cyanrepl`（REPL）、`cyanlsp`（LSP）、`editors/vscode`（语法高亮）、`docs/manual.md`（使用手册）
- **标准库分层 + 在线包管理器**：`lib/std/`（`std_str` `std_math` `std_list` `std_io` `std_os`，`#include <std.cy>`）、`cypm`（在线注册表 `cyan-packages`、semver 回溯求解、传递依赖、`vendor/lock.json`；`init/pack/add/remove/install/list/search/build/run/index`）
- **命名空间 `namespace`**：`namespace liba { ... }` 内的函数/结构体/全局变为 `liba::name`，多库同名 `helper` 共存，支持 `liba::Point p;` 限定类型与块内自动解析
- **可恢复错误处理**：`try { ... } catch (e) { ... }` + `throw(msg)`（立即中止当前函数）；未捕获错误以退出码 1 结束并输出 `cyan: uncaught error: …`；失败的 I/O 调置 pending error，编译器在 try 体内每条语句后插检查跳 catch；`err_get()/err_msg()/err_clear()` 可手动检查；fatal trap（除零/越界/空指针）仍终止程序
- **动态数组 `list`**：可增长列表（`list_push/pop/get/set/insert/remove/len/contains/sort/reverse/clear/join/clone`），句柄扩容后稳定，元素受 GC 追踪，可作为全局/函数参数/返回值/结构体字段
- **浮点 `double`**：64 位 IEEE 双精度（字面量 `1.5`/`1e3`、`+ - * /`、比较、`print_double`/`to_double`/`double_to_int`、可作为结构体字段、函数参数/返回值、全局变量与指针所指类型；不新增字节码指令，三后端共享原生辅助实现）
- **结构体与指针**：`struct Name { int x; string tag; ... };`（扁平结构体，自动清零构造，按句柄传参/返回）、
  指针 `T *p`、`&x`、`*p` 读写、`p->field` 访问；GC 统一管理结构体块与字符串字段
- **自动内存回收**：字符串与数组由保守 mark/sweep GC 自动回收（安全点检查 + 自适应阈值），
  也可显式调用 `gc()` 立即回收，`gc_stats()` 查看水位、`gc_trim()` 归还空闲页
- **现代控制流**：`if/else`、`while`、`for`、`do..while`、`switch/case/default`（含贯穿与 `break`/`continue`）、
  三元 `?:`、`break`/`continue`、递归
- **表达式**：全部 C 优先级算术/位运算/比较/逻辑运算（`&&` `||` 短路）、复合赋值
  `+= -= *= /= %= &= |= ^= <<= >>=`、前后缀 `++`/`--`、字符字面量 `'A'`、`\xHH` 转义
- **字符串友好**：`+` 拼接、`==`/`!=` 与 `< <= > >=` 比较、`+=` 追加，`str_find/str_replace/str_split/str_upper/str_lower/str_trim/...`
- **预处理器与多文件**：`#include`（`-I` 搜索路径、include-once）、`#define`/`#undef`、`#ifdef`/`#ifndef`/`#else`/`#endif`、`#error`，带精确的 `file:line` 诊断；`cyanc --lib` 编译无 `main` 的库单元、`cyanc --check` 只检查不产出
- **标准内建库**：字符串、数学（`abs/min/max/pow_i/isqrt/gcd`）、文件与目录（`file_read/file_write/file_append/file_exists/list_dir/make_dir/remove_file/remove_dir/cwd`）、
  排序（`arr_sort`/`str_sort`）、参数（`arg_count/arg_get`）、`read_line`/`eof`、`time_ms`、`time`（挂钟秒）、`rand`/`srand`、`getenv`、`exit`
- **带位置的运行时错误**：trap 输出含函数名、源码行号与字节码 pc（CYB v2 行号表，解释器与 AOT 给出）
- **清晰的字节码**：35 条指令、单字节操作码 + 小端操作数，`cyanvm --dis` 可反汇编
- **健壮的加载器**：越界/截断/魔数校验，VM 栈溢出保护，除零安全

## 构建

```bash
make            # 生成 build/cyanc build/cyanvm build/cyanaot build/cyanas
make test       # 运行全部语言测试（解释器 + JIT + AOT 三方比对）
make install    # 安装到 /usr/bin（可加 DESTDIR=）
```

只依赖：C 编译器（gcc/clang/tcc）+ `python3`（仅用于把运行时源码内嵌进 `cyanaot`）。

## 用法

```bash
cyanc prog.cy -o prog.cyb        # 编译（省略 -o 时默认同名 .cyb）
cyanc -E prog.cy                 # 只预处理
cyanvm prog.cyb [args...]        # 运行（JIT 默认开启；CYAN_JIT=0 强制解释器）
cvm prog.cyb [args...]           # 同 cyanvm（安装时创建的短名符号链接）
cyanvm --dis prog.cyb            # 反汇编
cyanaot prog.cyb -o prog         # 提前编译为本机可执行文件
cyanas prog.cya -o prog.cyb      # 从字节码汇编
```

环境变量：

| 变量 | 作用 |
|---|---|
| `CYAN_JIT=0` | 禁用 JIT，强制用解释器（只有 `0` 走解释器；`CYAN_JIT=1` 与不设置等价，均为 JIT） |
| `CYAN_JIT_DUMP=1` | 打印 JIT 生成的机器码（调试） |
| `CYAN_NO_AOT=1` | `tests/run_tests.sh` 跳过 AOT 测试 |
| `CYAN_BIN=dir` | 测试脚本使用的产物目录（默认 `build/`） |
| `AOT_CC=cc` | `cyanaot` 指定 C 编译器（默认找 tcc/gcc/cc） |

## 语言速览

```c
#include "util.cy"
#define LIMIT 10

int counter = 0;
int table[8];

bool is_even(int n) { return n % 2 == 0; }

int main() {
    string name = "Cyan";
    print("Hello, " + name);

    for (int i = 0; i < LIMIT; i++) {
        if (i % 3 == 0) continue;
        counter += i;
    }

    switch (counter) {
        case 27: print("twenty-seven"); break;
        default: print(counter);
    }

    strings parts = str_split("a,b,c", ",");
    for (int i = 0; i < arr_len(parts); i++) puts(parts[i] + " ");

    print(counter > 20 ? "big" : "small");
    return 0;
}
```

完整语法见 [docs/language.md](docs/language.md)，字节码规范见 [docs/bytecode.md](docs/bytecode.md)。
`examples/` 下有可直接运行的示例：`hello` `fib` `fizzbuzz` `primes` `sort` `wordcount` `palindrome`。

## 兼容性与迁移

> **⚠ 破坏性变更（v1.0.1 起）**：数组越界（读或写）以前静默返回 0 / 忽略写，现在会触发 runtime trap
> （stderr `cyan: runtime error: array index out of bounds`，退出码 70）。**Aether OS 里现存的 `.a` 程序
> 若存在越界访问，重新编译后将从“静默错值”变为“当场终止”**，升级前请检查下标边界。
> 除零/取模零、递归超过 2000 帧、`const` 赋值、`string` 共享可变缓冲区等语义变化与逐项迁移建议，
> 见 [docs/language.md §12](docs/language.md#12-从-aether-c--v100-迁移破坏性变更)。

## 性能基准

`benchmarks/` 下提供 `fib`、`loop`、`array`、`str`、`mandel` 五个基准，`bash benchmarks/run.sh` 会在
解释器 / JIT / AOT 三个后端上分别计时。当前 x86_64 实测（注：AOT 默认 `-O3`，JIT 原生栈帧直接调用）：

| benchmark | 解释器 | JIT | AOT |
|---|---:|---:|---:|
| `fib(32)` | 0.161 s | 0.025 s | 0.011 s |
| 20M 次 `i % 7` 循环 | 0.522 s | 0.096 s | 0.016 s |
| 10M 次数组读取 | 0.271 s | 0.046 s | 0.008 s |
| 200k 次 `+=` 拼接 | 0.009 s | 0.004 s | 0.003 s |
| `mandel` 512×384 double 运算 | 1.527 s | 0.229 s | 0.035 s |

AOT 与 JIT 的浮点运算（`+ - * /`、比较、`to_double`/`double_to_int`）都直接生成原生 SSE2 / NEON
指令，不再逐条调用运行时。`mandel` 的 AOT 时间与同机 gcc -O2 编译的 C 版本（33 ms）几乎一致。

JIT 递归/调用已不再有堆帧与 C helper 开销：JIT 到 JIT 调用是原生 `call`/`blr`，
`fib(32)` 相对解释器约 6.5×，与 AOT 的剩余差距主要来自逐条字节码翻译的指令开销。

详细说明见 [benchmarks/RESULTS.md](benchmarks/RESULTS.md)。

## 目录结构

```
include/    cyan.h（字节码定义与加载器）、cyanrt.h（运行时 ABI）、cyan_libc.h、cyanjit.h
src/        cyanc.c cyanvm.c cyanrt.c cyanjit_x64.c cyanjit_arm64.c cyanaot.c cyanas.c bytecode.c
lib/std/    标准库（str/math/list/io/os + std.cy 伞文件）
tests/      run_tests.sh + cases/*.cy（含期望输出）+ errors/*.cy（诊断用例）
examples/   示例程序
docs/       language.md、bytecode.md、stdlib.md、cypm.md、manual.md、tools.md
tools/      gen_embed.py（把运行时内嵌进 cyanaot）、cypm.py、cyanfmt.py、cyanlint.py、cyanrepl.py、cyan_lsp.py
editors/    vscode/（语法高亮扩展）
```

## 测试

`bash tests/run_tests.sh` 会：

1. 对 `tests/cases/*.cy` 逐一编译，分别在**解释器**、**JIT**、**AOT** 三种后端运行并比对期望输出；
2. 检查 `tests/errors/*.cy` 的诊断信息（`file:line: error: ...`）；
3. 对 `tests/traps/*.cy` 校验三个后端都以退出码 70 终止并输出同一条 runtime error；
4. 校验字节码汇编器与字节码加载器（拒绝截断/错误魔数的文件）；
5. 端到端跑一遍 `cypm`（pack → init → add → run）；
4. CI 还会交叉编译 AArch64 并用 QEMU 跑同一套测试（覆盖 ARM64 JIT 后端）。

## 许可

[Apache License 2.0](LICENSE)
