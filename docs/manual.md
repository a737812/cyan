# Cyan 使用手册

Cyan 是一门面向系统编程的静态类型编译型语言：一套源码同时支持**解释器**（`cyanvm`，`CYAN_JIT=0`）、
**JIT**（`cyanvm` 默认，x86_64 / AArch64 原生机器码）和 **AOT**（`cyanaot`，生成 C 再编译为本机 ELF / 共享库）三种执行后端。
三个后端逐字节一致，并共享同一套内嵌运行时（GC、字符串、列表、map、结构体、FFI、GUI）。

## 1. 安装与构建

```sh
make -j4            # 生成 build/{cyanc,cyanvm,cyanaot,cyanas,cypm,cyanfmt,cyanlint,cyanrepl,cyanlsp}
make test           # 运行 98+ 项测试（VM / JIT / AOT 三后端比对 + 工具链）
sudo make install   # 安装到 /usr/bin 与 /usr/share/cyan/std
```

依赖：C 编译器（gcc / clang；AOT 也支持 tcc）+ python3（仅嵌入运行时代码生成与脚本工具）。

## 2. 工具链

| 工具 | 作用 |
|---|---|
| `cyanc` | 编译器：`.cy` → `.cyb` 字节码。`-I dir` 头文件目录、`-E` 只预处理、`--check` 只检查、`--lib` 编译无 `main` 的库 |
| `cyanvm` | 解释器 + JIT：`CYAN_JIT=0` 强制纯解释；`cvm` 是它的软链 |
| `cyanaot` | 提前编译：`.cyb` → 本机可执行文件 / `.so`（见 §6） |
| `cyanas` | 汇编器：文本汇编 `asm` 指令 → `.cyb` |
| `cypm` | 包管理器（在线注册表、语义化版本、传递依赖，见 docs/cypm.md） |
| `cyanfmt` | 代码格式化：`cyanfmt file.cy`、`cyanfmt -i file.cy`、`cyanfmt --check file.cy` |
| `cyanlint` | 静态检查：编译器诊断 + 风格检查；`--strict`、`--json` |
| `cyanrepl` | 交互式 REPL：状态跨输入保持，表达式直接求值打印 |
| `cyanlsp` | Language Server（stdio）：诊断、补全、悬停（VSCode 等编辑器接入） |
| `editors/vscode` | VSCode 扩展：语法高亮、括号匹配、缩进规则 |

## 3. 语言速览

完整参考见 [language.md](language.md)。

```cyan
struct Point { int x; int y; };
enum Color { RED, GREEN = 5, BLUE };
namespace math { int sq(int x) { return x * x; } }

int add(int a, int b) { return a + b; }
int apply(int (*f)(int, int), int a, int b) { return f(a, b); }

int main() {
    int (*fp)(int, int) = add;
    print(fp(1, 2));            // 3
    print(apply(&add, 3, 4));   // 7
    map m = map_new();
    map_set(m, "k", 42);
    print(map_get(m, "k"));     // 42
    double x = 1.5 / 2.0;
    print(x);                   // 0.75
    string s = format("x=%d %.2f", 7, 1.5);
    print(s);
    try { throw("boom"); } catch (e) { print(e); }
    return 0;
}
```

已覆盖的语言特性：`int/double/string/bool`、数组（int / double / struct / string）、`list`、`map`、
结构体（嵌套、按值拷贝、结构体数组、字段 `+=`/`++`）、指针与 `&`/`*`、`const`/`enum`/`static`、
`namespace`（可嵌套）、`switch`、`for/while/do`、`break/continue`、`try/catch/throw`、
`format`、函数指针（`ret (*fp)(args)`、`&fn`、间接调用）、可变参数 FFI（`ffi_open/ffi_sym/ffi_call/ffi_invoke`）、
GUI（`gui_open/close/poll/width/height/set_title/set_size/fullscreen/resized/focused/focus_gained/focus_lost/alert`、`gui_clear/pixel/rect/rect_line/line/circle/circle_line/ellipse/ellipse_line/triangle/text/text_ex/text_width/text_height/flush`、`gui_mouse_*/gui_key*/gui_clipboard_*` 与 `gui_button/gui_checkbox/gui_slider/gui_input`）、字符串下标读写、常量折叠与数组初始化器。

## 4. 内存与运行时

- 保守标记/清除 GC，字符串、数组、list、map、结构体对象自动回收；`gc()` 可显式触发，`gc_stats()` 查看 GC 水位，`gc_trim()` 把空闲堆页归还系统。
- 字符串 `+=` 原地追加（摊还 O(1)）；字符串字面量只读，首次追加自动复制。
- 运行时错误（越界、除零、栈溢出等）打印 `cyan: runtime error: …` 并以 70 退出；未捕获的 `throw` 以 1 退出。

## 5. 模块与标准库

`#include <file.cy>` 按头文件目录搜索；`lib/std/` 提供 `std_str`、`std_math`、`std_list`、`std_io`、`std_os`
（`#include <std.cy>` 一次引入）。`cypm` 管理第三方包。

## 6. AOT 高级用法

```sh
cyanaot prog.cyb -o prog                 # 本机可执行文件
cyanaot prog.cyb -o prog -g              # 带 DWARF 行号信息（#line + gcc -g）
cyanaot prog.cyb -o arm.bin --target aarch64-linux-gnu   # 交叉编译（需 aarch64-linux-gnu-gcc）
cyanaot lib.cyb --lib -o libmath.so --header math.h      # 共享库 + 头文件
CYAN_AOT_OPT="-O3 -flto" cyanaot prog.cyb -o prog        # 多个编译开关（按空白拆分）
cyanaot prog.cyb -o prog --emit-c        # 同时把生成的 C 写到 prog.c
cyanaot prog.cyb --c-only --c-file prog.c   # 只输出 C，不编译
```

`--lib` 导出的 C ABI 为 `int64_t cyan_<name>(int64_t a0, …)`，首次调用前可执行 `cyan_lib_init()`
（导出的包装函数会自动调用它）。`--export a,b` 选择导出函数；缺省导出除 `main`/`__init__` 外的全部函数。

## 7. 编辑器集成

- VSCode：安装 `editors/vscode` 目录（`code --extensionDevelopmentPath=editors/vscode`）。
- LSP：`cyanlsp` 通过 stdio 提供 `textDocumentSync`、`completionProvider`、`hoverProvider`；
  诊断由 `cyanc --check -I lib/std` 生成，实时发布到编辑器。

## 8. 基准

`bash benchmarks/run.sh` 会跑 `fib / loop / array / str / mandel` 五个基准并输出三后端耗时，结果记录在
[benchmarks/RESULTS.md](../benchmarks/RESULTS.md)。
