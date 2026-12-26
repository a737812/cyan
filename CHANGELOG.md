# Changelog

## v2.12.0

补齐豆包对 Debian 版 Cyan 贪吃蛇报告里的 Cyan 平台三条硬限制，并修复进程退出码。

- **C1 GC 水位可见、空闲页归还**：新增 `gc_stats()`（返回 `objects=… bytes=… limit=… pending=… collected=…`）与 `gc_trim()`；每次 GC 回收后自动调用 glibc `malloc_trim(0)`（macOS 为 `malloc_zone_pressure_relief`）把空闲堆页归还操作系统，小 GUI 程序不再长期保持高水位 RSS；`gc()` 返回本次回收对象数保持不变。
- **C2 完整 UTF-8 / 中文文本渲染**：X11 后端优先 `dlopen("libXft.so.2")` 使用 Xft + fontconfig 渲染 UTF-8 文本（支持 `sans:lang=zh-cn:pixelsize=N` CJK 回退与抗锯齿，缺 Xft 时回退核心 X11 字体）；Windows 后端通过 `MultiByteToWideChar(CP_UTF8)` + `TextOutW` 输出 Unicode，`gui_text_ex` 使用 `CreateFontA("Microsoft YaHei")`；macOS 继续使用 `NSString stringWithUTF8String:` 并补齐字体/前景色属性；`gui_text_width` 改为 UTF-8 感知（ASCII `6*size` / 多字节字符 `12*size`）。
- **C3 resize / focus 事件**：新增 `gui_resized()`、`gui_focused()`、`gui_focus_gained()`、`gui_focus_lost()`。X11 增加 `FocusChangeMask` 并处理 `FocusIn/FocusOut/ConfigureNotify`；Windows 处理 `WM_SETFOCUS/WM_KILLFOCUS/WM_SIZE`；macOS 轮询 `isKeyWindow` 与视图 `bounds`。所有查询在每帧 `gui_poll()` 时刷新，无显示环境安全返回 0。
- **修复 main 返回值退出码**：`__init__` 在调用 `NAT_ERR_DIE` 后正确丢弃其 0 返回值并保留 `main()` 的返回值，VM / JIT / AOT 现在都按 `main` 低 8 位退出（`--version`/`--help`/未知参数等 CLI 退出码生效）。
- `tools/cyan_lsp.py` 的 `serverInfo.version` 与 `tools/cyanrepl.py` 版本提示更新为 2.12.0。
- 测试：`tests/cases/gui_full.cy` 覆盖 UTF-8 宽度、`gc_stats`/`gc_trim` 与 resize/focus 查询；总测试 105 项（含 `main()` 退出码检查），三后端逐字节一致。

## v2.11.0

补齐 GUI 全部能力：从基础的窗口/矩形/文本扩展为完整的单窗口即时模式 GUI 工具集，三平台后端同步实现并保持 VM / JIT / AOT 逐字节一致。

- **绘制原语**：`gui_pixel`、`gui_rect_line`、`gui_line`（Bresenham）、`gui_circle`/`gui_circle_line`（中点圆）、`gui_ellipse`/`gui_ellipse_line`、`gui_triangle`（扫描线填充）；全部复用统一的像素填充路径，在 X11 / Win32 GDI / Cocoa 显示列表上表现一致。
- **文本度量与字号**：`gui_text_ex(x, y, str, color, size)` 支持 1–32 倍字号（X11 加载像素字号核心字体、Windows `CreateFontA`、macOS `NSFont systemFontOfSize:`），配套 `gui_text_width` 与 `gui_text_height` 做布局；文本坐标统一为左上角锚点。
- **输入事件**：`gui_mouse_x/y`、`gui_mouse_down/pressed/released(1|2|3)`、`gui_mouse_wheel`；`gui_key`（本帧字符）、`gui_key_pressed(code)`、`gui_key_down(code)`，统一键码覆盖 ASCII、Backspace/Tab/Enter/Esc/Delete、方向键、Shift/Ctrl/Alt、Home/End/PageUp/PageDown 与 F1–F12。X11 使用 `XLookupString` + 完整事件掩码，Windows 在窗口过程处理 `WM_KEY*/WM_CHAR/WM_MOUSE*/WM_MOUSEWHEEL/WM_SIZE`，macOS 通过 `NSEvent` 轮询并回送 `sendEvent:`。
- **窗口控制**：`gui_width`/`gui_height`（随 `ConfigureNotify`/`WM_SIZE`/视图 bounds 实时更新）、`gui_set_title`、`gui_set_size`、`gui_fullscreen`（X11 EWMH `_NET_WM_STATE_FULLSCREEN`、Windows 最大化/还原、macOS `toggleFullScreen:`）；X11 注册 `WM_DELETE_WINDOW` 协议并安装错误处理器，窗口销毁后绘制安全空操作。
- **剪贴板**：`gui_clipboard_set` / `gui_clipboard_get`——X11 实现 `CLIPBOARD` 选区所有权、`SelectionRequest` 应答与 `SelectionNotify` 同步读取（支持 UTF8_STRING/XA_STRING/TARGETS），Windows 使用 `OpenClipboard/SetClipboardData/GetClipboardData`，macOS 使用 `NSPasteboard`。
- **基础控件**：`gui_button`、`gui_checkbox`、`gui_slider`、`gui_input`，全部无状态即时模式（由调用方保存状态），内置悬停/按下视觉与文本居中；`gui_input` 支持点击聚焦、字符追加、Backspace 编辑与光标显示。
- **平台修复**：macOS `setNeedsDisplay:` 补齐 BOOL 实参、移除空 IMP 的 `isFlipped` 方法并为文字补齐前景色/字体属性；Windows `gui_close` 真正调用 `DestroyWindow`；X11 文本与 Windows/macOS 统一左上角锚点。
- 新增 `tests/cases/gui_full.cy`（无显示环境下覆盖全部新增函数，三后端一致），总测试 104 项全过；`docs/language.md §5.3`、`docs/bytecode.md`（CYB v13 / NAT 142 项）、`README.md`、`examples/gui_demo.cy` 同步更新。

## v2.10.0

补齐豆包 28 项清单最后两项（multiret、generic），清单 10 项缺口全部关闭。

- **多返回值**：返回类型 `(T1, T2, …)` 或 `T1, T2, …` 声明的函数；`return (a, b);` 构造元组（运行期为 list 句柄）；
  解构赋值 `q, r = f();`、`(q, r) = f();`；`tuple t = f();` 类型与变量。三后端一致。
- **C11 `_Generic`**：`_Generic(ctrl, int: e1, double: e2, string: e3, default: e4)` 按控制表达式的静态类型选择分支
  （未选中的分支只跳过不求值、不生成代码）；`char` 与 `int` 同一类型；无匹配无 default 编译报错。
- 新增 `tests/cases/multiret_generic.cy`（多返回值 + 解构 + `_Generic`），总测试 103 项全过。

## v2.9.0

- **可变参数函数（`...`）**：`int f(int n, ...)` 与 `int f(...)`；调用点把额外实参打包成隐藏 list 传入。
  提供 `va_list`（预定义 typedef）、`va_start(ap, last)`、`va_end(ap)`、`va_arg(ap, int|double|string)`（C 风格，自动推进游标），
  以及便捷接口 `va_count()`、`va_arg(i)`/`va_get(i)`；tokenizer 新增 `...` 记号。三后端一致。
- **嵌套函数**：函数体内定义函数（可递归、可访问外层局部变量），外层变量通过捕获提升为隐藏全局
  （定义点自动初始化、内外层读写共享）；支持 `static`/`inline` 前缀与 typedef 返回类型。
- 预定义常用 typedef 别名：`va_list`、`size_t`、`ssize_t`、`int64_t`、`uint64_t`。
- 新增 `tests/cases/varargs.cy`（varargs + 嵌套函数/捕获/递归），总测试 102 项全过。

## v2.8.0

C 兼容层集中补齐（豆包 28 项清单中的 typedef / struct_recursive 及多项 C 语法糖）。

- **`typedef`**：基础类型、指针、结构体（含 `typedef struct Name { ... } Alias;`、匿名 `typedef struct { ... } Alias;`、`typedef struct Name Alias;`）别名；别名可用于变量/参数/返回值/字段类型；命名空间内 typedef 会加上命名空间前缀。
- **前向声明与自引用结构体**：`struct Node;` 前向声明；`struct Node { int val; struct Node *next; };` 指针自引用；`Node a; a.next = &b; ... cur = cur->next;` 链式遍历；按值包含未定义结构体编译期报错。`struct Name` / `union Name` 前缀类型写法可用。
- **`union`**：字段共享槽位 0（`StructDef.foff[]` 字段偏移，FGET/FSET 与字段取址统一走偏移）；支持嵌套 union/结构体、`typedef union`、匿名 union 字段；`EMIT` 字段初始化、按值复制照常工作。
- **`goto` / 标签**：`label:` 与 `goto label;`，函数作用域标签表 + 跳转回填（支持前向、后向跳转；未定义标签报错）。
- **`char` 与整数修饰符**：`char`（字符字面量 `'A'`/`'\x41'` 已由词法器支持）、`short`/`long`/`unsigned`/`signed` 归一为 64 位 int。
- **`inline`**：函数前的 `inline` 关键字被接受。
- 指针类型可接受整数 0 赋值，且可与 0 比较（空指针语义）。
- 新增 `tests/cases/c_compat.cy`（typedef/递归链表/goto/char/unsigned/inline/union），总测试 101 项，三后端逐字节一致。

## v2.7.3

- **修复 Linux `gui_alert` 阻塞**：仅在有 `DISPLAY` 时用 `xmessage -timeout 5`（或 `zenity`）以后台分离方式弹出，
  `system()` 立即返回、程序不再等待对话框关闭；无 `DISPLAY` 时直接返回 0。`make test` 在 `DISPLAY=:99.0` 等 X 环境下不再卡住。
- **修复 `cyanaot --emit-c` 覆盖输出文件**：
  - `--emit-c`：把生成的 C 写到 `<out>.c`，**同时**照常编译出 `<out>` 二进制（不再把 `-o` 目标改写成 C 文本）；
  - `--c-file <path>` / `--emit-c=<path>`：把 C 写到指定路径并继续编译；
  - `--c-only`：只输出 C（写到 `--c-file` 或 `-o` 指定路径）不编译二进制。
- 测试增加 `--emit-c` 产物检查（二进制存在且同名 `.c` 生成）。

## v2.7.2

- **AOT 虚拟栈提升为静态槽位**：`cyanaot` 在生成 C 前对每个 pc 做抽象栈深度分析（`aot_stack_analyze` 输出逐 pc 深度表），
  生成的 C 不再使用 `st[sp++]` 动态索引，而是按常量下标读写 `S[0..smax-1]` 静态槽位；C 编译器的 SRA / 寄存器分配
  可把整个操作数栈和局部量整体提升到机器寄存器（生成代码里不再有 `sp` 变量与虚拟栈内存流量）。
- **AOT 函数 ABI**：`fnbody_<i>` 改为按值接收显式形参（`i64 p0, i64 p1, …`），直接调用不再构造参数数组；
  递归深度保护移入 `fnbody_<i>` 入口与所有返回路径（间接调用 / `fntab` 包装 `fn_<i>` 保持 `const i64 *` 签名）。
- 不可达的字节码指令在生成 C 时按指令长度跳过，仅保留标签。三后端测试 99 项全过，输出一致。
- 函数指针支持 `void` 返回类型（`void (*f)(int) = fn;`）；测试 `fnptr.cy` 覆盖 void 指针与 `&fn` 取址。

## v2.7.1

- **`format()` 完整 printf 风格**：解析标志（`- + 空格 # 0`）、字段宽度（数字或 `*`）、精度（`.N` 或 `.*`）与长度修饰（忽略），
  支持 `%d %i %u %x %X %o %c %s %f %F %e %E %g %G %p %a %A %%`；`%*d` / `%.*f` 从实参列表多取一个 int 作为宽度/精度；
  超长字符串（>200 字节）也正确应用精度与左右对齐。VM / JIT / AOT 三后端逐字节一致。
- 新增 `tests/cases/format_prec.cy/.out`（总测试 99 项）。
- 说明：函数指针已在 v2.7.0 实现（`int (*fp)(int, int)` 局部/全局/参数/static、`&fn`、间接调用 `OP_CALLI`）。

## v2.7.0

语言能力、共享库导出、工具链与性能的整批升级。

### 语言 / 运行时
- **函数指针**（`int (*fp)(int, int) = add;`）：局部、全局、参数、`static` 局部声明；函数名或 `&fn` 作为值；
  `fp(a, b)` 间接调用（字节码新指令 `OP_CALLI`，CYB v12，VM / JIT x64 / JIT arm64 / AOT 全部实现）；
  `==` 比较函数指针；函数指针参数可传回调；类型/参数个数编译期检查，运行期检查函数索引与实参个数。
- **内建 `map`**：字符串键到 64 位整数的开放寻址哈希表（FNV-1a），`map_new/map_set/map_get/map_has/map_del/map_len/map_keys/map_clear`
  （NAT 103–110），GC 自动回收（键为独立副本，值参与标记）；三后端一致。
- **macOS GUI 窗口后端**：通过动态 Objective-C 运行时（objc_msgSend / NSApplication / NSWindow / 自定义 NSView 子类绘制）
  实现 `gui_open/clear/rect/text/flush/close`；`gui_alert` 在 Linux/BSD 使用 xmessage/zenity 回退。
- 运行期 GC 轮询改为 `cyanrt_gc_pending_flag` 守卫（AOT/JIT/VM 只在有待回收对象时才调用 `cyanrt_gc_poll`），
  热点路径少一次函数调用；`rt_format` 小结果走栈缓冲，避免每次调用的堆分配；AOT/JIT 浮点内联保持不变。

### AOT / 链接
- `cyanaot --lib [--export a,b] [--header out.h] -o libx.so`：生成共享库（`-shared -fPIC`）与 C 头文件，
  导出 `int64_t cyan_<name>(int64_t a0, ...)` 包装（自动初始化常量池/全局/GC 根），可从 C 宿主直接调用。
- `cyanaot --target <triple>`：选择 `<triple>-gcc` 交叉编译器（如 `aarch64-linux-gnu`）。
- `cyanaot -g/--debug`：在生成的 C 中插入 `#line` 指令并传 `-g`，ELF 含源码行号调试信息。
- 运行时代码生成：`cyan_lib_init()` 供共享库使用；`.cyb` 版本升至 12。

### 工具链
- `cyanfmt`：源码格式化（缩进、空白、`--check`、`-i`）。
- `cyanlint`：编译器诊断（`cyanc --check`）+ 风格检查，`--strict`、`--json`。
- `cyanrepl`：交互式 REPL（跨输入保持声明与语句状态，表达式自动求值打印）。
- `cyanlsp`：stdio LSP 服务器（诊断发布、关键字/内建补全、悬停）。
- `editors/vscode`：VSCode 扩展（TextMate 语法、括号/缩进配置）。
- `docs/manual.md`（使用手册）与 `docs/tools.md`（工具说明）。

### 测试
- 新增 `tests/cases/fnptr.cy`、`tests/cases/map.cy`（三后端比对）；
  `tests/run_tests.sh` 增加 cyanfmt / cyanlint / cyanrepl / `cyanaot --lib`（含 C 宿主调用）端到端检查；共 98 项。

## v2.6.1

浮点原生代码生成（AOT 与 JIT 的 x86_64 / AArch64 三个后端）。

- **AOT 浮点内联**：`cyanaot` 不再把 `FADD/FSUB/FMUL/FDIV/FNEG/FLT/FLE/FGT/FGE/FEQ/FNE/TO_DOUBLE/DOUBLE_TO_INT`
  降级为 `cyanrt_native()` 跨编译单元调用，而是直接生成 C 的 `double` 表达式（位模式与 `double` 用 union
  互转，gcc 会优化成单条 `mulsd/addsd/...`）；同时这些指令不再写 `cyanrt_trap_*` 全局、不再调
  `cyanrt_gc_poll()`。
- **JIT 浮点内联**：x86_64 用 SSE2（`movsd/addsd/subsd/mulsd/divsd/ucomisd` + `setcc`、`cvtsi2sd`/`cvttsd2si`、
  符号位异或取负）直接生成机器码；AArch64 用 `fadd/fsub/fmul/fdiv/fneg/fcmp/cset`、`scvtf`/`fcvtzs` 直接生成。
  比较运算正确处理 NaN（无序时 `< <= > >= ==` 为 0、`!=` 为 1）。
- **`CYAN_AOT_OPT` 支持多个开关**：按空白拆分后逐个传给 C 编译器（如 `CYAN_AOT_OPT="-O3 -flto"`）。
- 新增 `benchmarks/mandel.cy`（512×384 Mandelbrot 逃逸时间，纯 double 运算）。
- 新增 `tests/cases/float_cmp.cy`（浮点比较含 NaN、取负、类型转换，三后端逐字节比对）。

性能（x86_64, `-O3`，本仓库基准）：

| 基准 | v2.6.0 解释器 | v2.6.0 JIT | v2.6.0 AOT | v2.6.1 解释器 | v2.6.1 JIT | v2.6.1 AOT |
|---|---:|---:|---:|---:|---:|---:|
| `mandel`（纯 double 运算） | 1.55 s | 0.53 s | 0.40 s | 1.53 s | 0.23 s | **0.035 s** |

含 589,824 字节 PPM 拼装（每像素 `format` + `str_append`）的完整渲染器：AOT 403 ms → 113 ms，
纯数学部分 34 ms（同机 gcc -O2 的 C 版本 33 ms），输出 md5 一致。

## v2.6.0

大批量消除能力缺口（豆包批次一/二 + FFI 扩展 + 真·在线包管理器）。

### 语言
- **`enum`**：`enum [Name] { A, B = 5, C };`，枚举值进入常量表（可用于数组大小、全局初始化、`switch case` 值、表达式）。
- **常量折叠**：`const int N = <常量表达式>` 与枚举值可在任意常量表达式（`+ - * / %`、括号、一元负号、`~`）中使用；数组大小、全局初始化均用该求值器（`int a[N + 1]`）。`int g = 1 + 2 * 3;` 全局初始化可用。
- **数组初始化器**：`int a[N] = {1, 2, 3}`、`int a[] = {1, 2}`（自动推断长度）、`string s[2] = {"a", "b"}`、`double xs[3] = {1.5, 2.5, 3.0}`（局部支持任意表达式元素）；全局 `int G[3] = {…}`、`double GD[3] = {…}`。支持尾部逗号。
- **`format(fmt, ...)`**：`%d %s %f(%.6f) %g(%.15g) %x %c %%`，按实参类型分派，返回 `string`。
- **嵌套结构体（按值）**：`struct Conf { Db db; int workers; };` 与 `a.b.c` / `p->b.c` 多级字段读写（含 `=`/`+=`/`++`），嵌套字段自动递归构造，结构体字段赋值复制。
- **全局结构体数组** `P garr[3]`；**结构体数组初始化器** `P arr[2] = {a, b}` / `P arr[] = {…}`（元素按值复制）。
- **`double` 数组**：`double a[3]`、`double a[] = {…}`、下标/复合赋值、`arr_len`；元素类型为 `double`（新类型 `TY_FARR`）。
- **字符串下标读写**：`s[i]` 读字符码（越界 -1）；`s[i] = code`、`s[i] += n` 原地修改（字面量自动复制成可变副本并写回变量）。
- **嵌套命名空间**：`namespace a { namespace b { ... } }` → `a::b::name`，任意级限定 `a::b::c::f()`；**限定全局变量赋值** `a::g = 9`、`+=`、`++`。
- **`static` 局部变量**：`static int c = 0;`（也支持 `double`/`string` 字面量与 `list`），底层为隐藏全局 `__static_<func>_<name>`，跨调用保持状态。
- **未使用变量警告**：`cyanc: <file>: warning: unused variable 'x'`（参数与 `_` 开头的名字不警告）。

### FFI
- **`ffi_invoke(fn, args...)` / `ffi_invoke_d(fn, args...)`**：混合 `int`/指针/`string`（自动 `ffi_to_cstr`）/`double` 实参（≤6 GP + 8 FP 寄存器），`double` 返回值，**支持可变参数函数**（`printf`/`snprintf` 等）。
  - x86_64：内联汇编 trampoline，按 SysV 要求设置 `%al` = 向量寄存器个数；AArch64：AAPCS64 独立分配 GP/FP 寄存器，C 原型调用即可（`ffi_invoke_d` 用 `double` 返回原型）。

### 包管理器 `cypm`（真在线注册表）
- 在线注册表：默认 `https://api.github.com/repos/a737812/cyan-packages/contents/index.json`（仓库 `a737812/cyan-packages` 已上线，含 `strutil` 1.0.0/1.2.0、`mathx` 1.0.0/1.1.0（依赖 `strutil ^1.0.0`）/2.0.0），可用 `CYPM_REGISTRY` 覆盖。
- **semver 回溯求解**（`^` `~` `>=` `<=` `>` `<` `=` `*`、空格/逗号组合约束）、**传递依赖**（读每个包自己的 `cyan.json`）、`vendor/lock.json` 锁定解析结果。
- 新命令：`cypm add <name[@constraint]>`、`cypm search [term]`、`cypm index <dir>`；`list` 展示直接+传递依赖；`build` 自动加所有已安装包与 `lib/std` 的 `-I`。
- 本地 `file:` 依赖仍可用（包开发时）。

### 字节码（CYB v11）
- 不新增指令；`NAT_COUNT` 100 → 103：`format(100) str_set(101) ffi_invoke(102)`。
- 测试：88 项全过（新增 `lang_batch1` `format` `string_set_farr` `global_arrays` `nested_ns_static` `ffi_invoke` 及 cypm 在线解析端到端用例；移除已不再成立的 3 个旧错误用例 `double_array` `ns_nested` `str_index`）。

## v2.5.0

标准库分层 + 包管理器（"能写软件"档第七步）。

### 标准库 `lib/std/`（Cyan 源码模块，命名空间隔离）
- `str.cy` → `std_str`：`starts_with` `ends_with` `contains` `repeat` `reverse` `pad_left` `pad_right` `words`（按空白切词， 占位后 `str_split`）`join` `split_lines` `strip_prefix` `strip_suffix` `is_space`。
- `math.cy` → `std_math`：`clamp` `min3` `max3` `sign` `avg` `abs_diff` `lcm` `is_prime` `factorial` `sum_range`。
- `list.cy` → `std_list`：`sum` `product` `max_val` `min_val` `index_of` `range(start,end,step)` `filled` `concat` `slice` `join_ints`。
- `io.cy` → `std_io`：`read_lines`（读失败时 `err_get()` 为 1）`write_lines` `read_ints`。
- `os.cy` → `std_os`：`env` `basename` `dirname` `ext` `join_path` `last_index`。
- `std.cy` 伞文件一次 `#include <std.cy>`；编译加 `-I lib/std`（测试脚本与 `cypm build` 自动加）。文档 `docs/stdlib.md`。

### 包管理器 `cypm`（`tools/cypm.py`，`make` 产出 `build/cypm`，`make install` 安装；需 python3）
- 清单 `cyan.json`（name/version/dependencies）；包为 `dist/<name>-<version>.cypkg`（tar.gz 含 `cyan.json` + `src/`）；解包到 `vendor/<name>/`，编译时 `-I vendor/<name>/src`。
- 命令：`init` `pack` `add <file.cypkg|dir>` `remove` `install` `list` `build [--out]` `run [args]`。
- 环境：`CYAN_BIN`、`CYAN_STD`、`CYAN_RUNNER`（QEMU 等）。当前限制：仅本地 `file:` 依赖、无在线注册表与版本求解、平铺安装；见 `docs/cypm.md`。
- `Makefile`：新增 `build/cypm` 规则；`install` 安装 `cypm` 与 `lib/std/*.cy` 到 `/usr/share/cyan/std`。
- 测试：新增 `tests/cases/stdlib_std.cy`（标准库全 API 三后端比对）与 `run_tests.sh` 的 `cypm` 端到端用例（pack→init→add→run 输出 42/120）；83 → 85 项。字节码格式不变（CYB v10）。

## v2.4.0

命名空间 `namespace`（豆包清单最后一个"硬缺口"）。

### 语言
- 新关键字 **`namespace`** 与新记号 **`::`**：顶层 `namespace Name { ... }` 块，块内函数、结构体、全局变量名自动加上 `Name::` 前缀；不同命名空间的同名 `helper` / 同名 `Point` 可共存；同名 namespace 块可合并。
- 引用 `Name::name`：函数调用、全局常量读取、`&x`、结构体类型（`liba::Point p;`、`liba::Point mk()` 参数/返回类型）。词法新增 `::`，`parse_type` / `parse_primary` / `stmt_starts_struct_decl` 支持限定名。
- 块内自动解析：`find_struct` / `func_idx` / `find_global` 在当前命名空间活动时先查 `Name::name`，再回退全局名；局部变量始终优先遮蔽。嵌套命名空间报错 `nested namespaces are not supported`。
- 限制：不支持嵌套 namespace；不支持对限定全局变量直接赋值（需在命名空间内提供 setter）；`main` 须在全局。

### 字节码
- 不新增指令也不扩原生表（名字在编译期消解为 `ns::name` 平铺进函数/全局表），`CYB_VERSION` 仍为 10。
- 测试：新增 `tests/cases/namespace.cy`（两个命名空间同名 `helper`、常量、结构体、内部互调与全局同名函数对照，三后端比对）与错误用例 `ns_nested`（81 → 83 项）。

## v2.3.1

豆包 v2.2 复验三条问题中两条错误处理语义修复（第三条性能为测量噪声，见下）。

### 修复
- **P1：未捕获的 `throw` 静默 exit 0** → 现在 `main` 返回后若仍有 pending error，运行时向 stderr 打印 `cyan: uncaught error: <msg>` 并以退出码 **1** 结束（VM/JIT/AOT 一致）。实现：新增原生 `err_die(99)`，编译器在 `__init__` 调 `main` 之后发射。
- **P2：`throw` 不中断当前函数** → `throw(msg)` 现在立即中止当前函数：在 try 体内直接跳到 catch（跳过当前语句剩余部分，`print(fail(5))` 不再先打印 0）；不在 try 体内则立即 `return`（按返回类型给零值/空串），`if (bad) throw("x"); return parse(s);` 不会再执行 `parse(s)`。另外 try 体内每次用户函数调用/内建调用返回后也插入一次 `err_get()` 检查（仅在 try 体内，普通代码零开销）。
- 测试：`try_catch.cy` 更新（新增 `early()` 中止验证、错误码风格改由失败 I/O 触发）；新增 `tests/traps/uncaught_throw.cy`（期望退出码 1 + stderr `uncaught error: boom`；`run_tests.sh` 支持每个 trap 用例可选的 `.rc` 文件指定期望退出码）。80 → 81 项。

### 字节码（CYB v10）
- 不新增指令；`NAT_COUNT` 99 → 100，新增 `err_die(99)`。`CYB_VERSION` 升至 10。

### 关于性能
- 本地复测 `benchmarks/run.sh`：fib(32) 解释 0.159s / JIT 0.025s / AOT 0.0105s，loop 0.532/0.096/0.016，array 0.273/0.045/0.0074 —— 与 `benchmarks/RESULTS.md`（v1.2.0 口径）一致，沙盒内未见 AOT 退化；启动时间差异（1.9→2.7ms）未在本仓库复现为稳定信号（进程启动受页缓存/二进制大小影响）。本版未做启动优化，若后续复测仍稳定复现会专门处理。

## v2.3.0

跨平台 GUI 适配（"能写软件"档第六步）：最小即时模式单窗口 API。

### 语言 / 内建
- `gui_open(title, w, h)` → 1 成功 / 0 无显示或不支持；`gui_close()`；`gui_poll()`（处理事件，用户关窗返回 1）；`gui_flush()`。
- `gui_clear(color)`、`gui_rect(x, y, w, h, color)`、`gui_text(x, y, s, color)`：以 0xRRGGBB 颜色绘制。
- `gui_alert(title, msg)`：原生消息框（Windows `MessageBoxA`；macOS `CFUserNotificationDisplayAlert`；Linux 返回 0）。
- 无事件回调：即时模式，每帧「clear → 绘制 → flush → poll → sleep_ms」。

### 平台实现（全部在运行时内动态绑定，编译期不需要系统头文件）
- **Linux/BSD**：`dlopen("libX11.so.6")` + `dlsym` 绑定 `XOpenDisplay/XCreateSimpleWindow/XSelectInput/XMapWindow/XStoreName/XCreateGC/XSetForeground/XFillRectangle/XDrawString/XPending/XNextEvent/XFlush…`（XEvent 只读首字段 `type`，DestroyNotify=17 判定关窗）。X11 完整可用（已在 Xvfb 下验证 VM/JIT/AOT）。
- **Windows**：`LoadLibraryA("user32.dll"/"gdi32.dll")` + `GetProcAddress` 绑定 `RegisterClassA/CreateWindowExA/ShowWindow/UpdateWindow/PeekMessageA/TranslateMessage/DispatchMessageA/DefWindowProcA/GetDC/ReleaseDC/GetClientRect/FillRect/CreateSolidBrush/DeleteObject/TextOutA/SetTextColor/SetBkMode/MessageBoxA`。自绘 WNDCLASSA/MSG/RECT 结构（x64 布局），WM_CLOSE/WM_DESTROY(0x10/0x02) 判定关窗。**该路径未在本仓库 CI 上运行**（仅 Linux 有 CI）。
- **macOS**：仅 `gui_alert`（`dlopen` CoreFoundation → `CFStringCreateWithCString` + `CFUserNotificationDisplayAlert`）；窗口后端待补。
- **Android**：需 JNI，暂未适配。无显示环境 `gui_open` 返回 0，绘制调用安全空操作。

### 字节码（CYB v9）
- 不新增指令；`NAT_COUNT` 91 → 99：`gui_open(91) gui_close(92) gui_poll(93) gui_clear(94) gui_rect(95) gui_text(96) gui_flush(97) gui_alert(98)`。`CYB_VERSION` 升至 9。
- 测试：新增 `tests/cases/gui_api.cy`（无显示环境下全 0，三后端一致，79 → 80 项）与示例 `examples/gui_demo.cy`。

## v2.2.0

FFI（C ABI 动态调用）——"能写软件"档第五步。

### 语言 / 内建
- `ffi_open(path)` → dlopen 句柄（`""` 打开主程序/全局符号；失败返回 0 并设 pending error）；`ffi_sym(handle, name)` → 符号地址；失败同样设 error，可用 `ffi_err()` 或 `try/catch`。
- `ffi_call(fn [, a1 .. a6])` → 调用 C 函数（最多 6 个整数/指针实参，返回整数/指针；缺省实参补 0）。
- `ffi_call_i32(fn [, a1 .. a6])` → 同上但函数返回 32 位 `int` 并符号扩展（`strcmp` 等返回负数的函数必须用它：直接用 `ffi_call` 会把 eax 零扩展成无符号大数）。
- `ffi_to_cstr(s)` / `ffi_from_cstr(p)` / `ffi_free(p)`：C 字符串（`char *`）与 Cyan `string` 互转（复制，`malloc` 分配需 `ffi_free`）。
- 限制：不支持浮点实参/返回值、按值结构体、可变参数函数。

### 运行时 / 字节码（CYB v8）
- 不新增指令；`NAT_COUNT` 84 → 91：`ffi_open(84) ffi_sym(85) ffi_call(86) ffi_to_cstr(87) ffi_from_cstr(88) ffi_free(89) ffi_call_i32(90)`。`CYB_VERSION` 升至 8。
- `include/cyan_libc.h` 增加 `dlopen/dlsym/dlerror` 声明（glibc ≥ 2.34、musl 自带，无需 `-ldl`）。
- 测试：新增 `tests/cases/ffi.cy`（三后端比对：`dlopen(NULL)` 取 `strlen/abs/strcmp/getenv` 并校验错误路径；78 → 79 项）。

## v2.1.0

豆包复验 P0/P1 修复。

### 修复
- **P0：`list` 作为结构体字段为 NULL**：结构体构造（`NEWOBJ`，局部声明与全局 `__init__`）后，编译器为每个 `list` 字段自动 `list_new()` 注入空表——`struct S { list items; }; S s; list_push(s.items, 5);` 直接可用；与 `s.items = list_new();` 兼容。
- **P1：结构体赋值是别名**：`P b = a;` 与 `b = a;` 现在经 `obj_copy` 复制对象（C 值语义），改 `b.x` 不再影响 `a.x`；函数实参/返回值仍按句柄传。
- **P1：字段 list 下标类型推断错**：`s.items[i]` 读返回 int 槽、`s.items[i] = v` 支持赋值（`+=` 等复合仍报错提示用 `list_set`）；`p->items[i]` 同样可用。
- **P1：结构体数组不支持**：`P arr[N];`（局部，1..1024，元素自动构造，`list` 字段自动初始化）；`arr[i].f` 读/写/复合/自增；`P arr[]` 可作函数参数传句柄；不支持全局结构体数组与数组初始化器（明确报错）。
- 已知限制：结构体数组元素的整体赋值 `arr[i] = x` 仍为句柄别名（字段读写无碍）。

### 字节码（CYB v7）
- 不新增指令；`NAT_COUNT` 83 → 84，新增 `obj_copy(83)`（`rt_obj_copy`：rt_newarr(n) + 复制字段槽）。`CYB_VERSION` 升至 7。
- 结构体数组元素初始化由编译器展开为 `NEWARR` + 每元素 `DUP/PUSH i/PUSH nfields/NEWOBJ/[list 字段初始化]/ASTORE`。
- 测试：新增 `tests/cases/struct_array.cy`、`tests/cases/struct_list_field.cy`（三后端比对，76 → 78 项）。

## v2.0.0

可恢复错误处理（"能写软件"档第四步）。

### 语言
- 新语句 **`try { ... } catch (e) { ... }`**（`catch` 可省略变量写作 `catch { ... }`；`e` 为 `string`，作用域限于 catch 块；最多 16 层嵌套）。
- 新内建：`throw(msg)`（设置 pending error）、`err_get()`（0/1）、`err_msg()`（消息）、`err_clear()`。
- **可恢复错误与 fatal trap 分离**：`throw` 与失败的 I/O 内建（`file_read`/`file_write`/`file_append`/`make_dir`/`remove_file`/`remove_dir`）设置 pending error 并继续执行（返回 `""`/`0`）；除零、越界、空指针、递归过深等 fatal trap 不变，仍以退出码 70 终止。
- 机制：try 体内每条语句之后由编译器插入 `err_get()` 检查，非 0 则跳到 catch；进入 try 时先清除旧的 pending error；catch 入口取 `err_msg()` 存入 `e` 后 `err_clear()`。
- 不在 try 中时错误状态仍可读，即错误码风格：

```c
string s = file_read("x.txt");
if (err_get()) { print("read failed: " + err_msg()); err_clear(); }
```

### 运行时 / 字节码（CYB v6）
- 不新增字节码指令；`NAT_COUNT` 79 → 83：`err_get(79) err_msg(80) err_clear(81) throw(82)`。`CYB_VERSION` 升至 6。
- 运行时错误状态为固定 512 字节消息缓冲（不占堆、不需 GC 根）。
- 测试：新增 `tests/cases/try_catch.cy`（三后端比对，覆盖 throw/嵌套函数抛出/I/O 失败/循环内抛出/err_* 手动 API）、错误用例 `try_no_catch`（74 → 76 项）。

## v1.9.0

动态数组 `list`（"能写软件"档第三步）。

### 语言
- 新类型 **`list`**：可增长动态数组，元素为任意 64 位槽（int / double / string 句柄 / 结构体句柄）。
  `list xs;` 声明即创建空表；`list xs = list_new();` 或 `list b = list_clone(a);` 亦可；可作全局变量（自动空表）、函数参数/返回值、结构体字段。
- 下标：`xs[i]` 读（类型 int 槽；字符串元素用 `list_get_str(xs, i)`）；`xs[i] = v` 写（只支持 `=`，`+=`/`++` 报错并提示用 `list_set`）；越界 trap `list index out of bounds`；`arr_len(xs)` 等价 `list_len(xs)`。
- 内建：`list_new`、`list_push`（返回新长度）、`list_pop`、`list_get`、`list_get_str`、`list_set`、`list_len`、`list_insert`、`list_remove`、`list_clear`、`list_reverse`、`list_sort`（shell sort，按有符号 64 位）、`list_contains`、`list_join(xs, sep)`、`list_clone`（浅拷贝）。
- 不新增字节码指令；全部走 CALLN 原生辅助 64–78。

### 运行时 / 字节码（CYB v5）
- 表示：list 句柄指向 3 槽 GC 数组头 `[len, cap, data]`，`data` 是 `rt_newarr(cap)` 块；扩容时换新 data 块（旧块交 GC 回收），**句柄不变**。因为 `data` 是 GC 数组对象，收集器会顺着 `head[2] → data → 元素` 追踪 list 里的字符串/结构体，不会误回收。
- `NAT_COUNT` 64 → 79；`CYB_VERSION` 升至 5。
- 测试：新增 `tests/cases/list.cy`（三后端比对）、`tests/traps/list_oob.cy`、错误用例 `list_elem_assign`、`list_arg_type`。

## v1.8.1

- 词法：支持不带小数点的指数形式浮点字面量 `1e3`、`1E-2`（此前只有 `1.0e3` 能识别；`1.5e` 这类残缺写法仍报 `malformed floating-point exponent`）。
- 测试：新增 `tests/cases/float.cy`（字面量/四则/比较/复合赋值/结构体字段/全局/指针）与 `double_array`、`double_cond`、`double_mix`、`double_mod` 四个错误用例。

## v1.8.0

浮点 `double` 支持（"能写软件"档第二步）。不新增字节码指令，全部通过 CALLN 原生辅助实现，解释器 / JIT / AOT 自动一致。

### 语言
- 新类型 **`double`**（64 位 IEEE-754 双精度，仍占一个 64 位槽）。字面量：`1.5`、`0.25`、`1.0e3`、`2.5e-1`（含指数）；一元 `-` 支持。
- 运算：`+ - * /`（两侧必须均为 `double`，与 `int` 混用为编译错误，需显式 `to_double`/`double_to_int`）；`%`、位运算、逻辑 `&& || !`、`if/while/for` 条件、`?:` 条件均拒绝 `double`。
- 比较：`< <= > >= == !=` 返回 `int`；除法按 IEEE 语义（除零得 inf/NaN，不 trap）。
- 复合赋值：`+= -= *= /=`；`print(x)` 多态支持浮点（`%.15g`）。
- 内建：`print_double`、`to_double`、`double_to_int`（向零截断）。
- 可作为结构体字段、函数参数/返回值、全局变量（常量初始化，可带 `-`）、指针目标类型（`double *p`）。
- 新增 `&x.f`：取结构体字段地址（`x` 的句柄 + 字段偏移）。
- 限制：暂不支持 `double` 数组。

### 字节码 / 后端（CYB v4）
- 不新增指令；原生辅助表由 50 扩到 64 项：`fadd(50) fsub(51) fmul(52) fdiv(53) fneg(54) flt(55) fle(56) fgt(57) fge(58) feq(59) fne(60) print_double(61) to_double(62) double_to_int(63)`，`NAT_COUNT=64`。
- `CYB_VERSION` 升至 4（原生表扩容；旧 v3 文件被拒绝）。
- 测试：新增 `tests/cases/double.cy`（三后端逐字节比对）与 4 个错误用例（混用 int/double、double 数组、浮点条件、`%` 浮点）。

## v1.7.0

结构体与指针（"能写软件"档第一步）：字节码 CYB v3 新增 7 条指令，三后端同步实现。

### 语言
- **`struct`**：顶层 `struct Name { int x; string tag; ... };`（最多 32 个结构体、每个 32 个扁平字段，
  字段可为 `int` / `string` / 指针）。`Name x;` 自动 `newobj` 构造并清零；`Name y = expr;` 从同类型表达式初始化；
  `x.f = e` / `x.f += e` / `x.f++` / `--` 均可；结构体作为句柄可作函数实参、返回值与全局变量（全局在 `__init__` 构造）。
  嵌套结构体字段不允许（可放指向结构体的指针）。
- **指针**：`int *p`、`string *p`、`Point *p`；`&x` 取局部/全局变量地址；`*p` 读，`*p = e` / `*p += e` 写；
  `p->f` 访问结构体字段（含 `p->f = e` / `+=` / `++`）。局部变量声明支持 `Point p;` / `Point *pp = &p;`。
- 结构体对象布局同数组（长度在 `[-1]`），GC 自动把字段作为根扫描并释放；字符串字段/指针字段在 GC 后保持有效。
- 新 trap：`null pointer dereference`、`null struct dereference`、`bad struct field index`。

### 字节码 / 后端（CYB v3）
- 新指令：`newobj`(0x44)、`fget`(0x45)、`fset`(0x46)、`addr_local`(0x47)、`addr_glob`(0x48)、
  `pload`(0x49)、`pstore`(0x4a)。`CYB_VERSION` 升至 3（旧 v2 文件被拒绝）。
- 解释器、x86_64/AArch64 JIT（含验证器栈深/操作数校验）、AOT（含栈深分析与生成代码、extern 声明）全部支持；
  JIT 与 AOT 的字段/指针操作通过运行时辅助 `rt_newobj/rt_fget/rt_fset/rt_pload/rt_pstore` 实现。

### 测试
- 新增 `tests/cases/struct_ptr.cy`（字段读写/复合赋值/++、结构体传参返回、指针读写、`p->f`、结构体指针字段、
  全局结构体/全局指针、GC 后字符串字段存活），以及 `struct_bad_field` / `struct_field_type` 编译期错误用例（共 64 项测试）。

## v1.6.0

修复块作用域回归 P0 + 多文件项目地基。

### 修复（P0 回归）
- **块内变量的槽位不再漏出 `nlocals`**：v1.5.0 的块作用域在退出块时把 `nlocals` 回退到外层值，
  导致 `__init__`/函数记录的 `nlocals` 只含外层槽位，而块内变量被分配到更大的槽号——VM/JIT/AOT
  只按 `nlocals` 清零局部变量并登记 GC 根，块内字符串会被 GC 提前回收（读出乱码/旧值），
  同时多出的槽位使槽数偏小、JIT/VM 帧变慢。现 `cyanc` 记录整个函数分配过的最大槽数
  `g_max_locals`，写回 `funcs[fi].nlocals`（= max(slot)+1），块作用域不影响外层可见性但槽位都被正确覆盖。

### 多文件 / 库单元
- **预处理器条件编译**：`#ifdef` / `#ifndef` / `#else` / `#endif`（32 层嵌套，未激活分支跳过所有指令）。
- **include-once**：同一解析路径的 `#include` 只展开一次，重复包含安全。
- **`-I <dir>`**：`#include` 搜索路径（可重复），先当前目录再按 `-I` 顺序查找。
- **`--lib`**：允许无 `main` 的文件编译为库单元（`__init__` 只执行全局初始化后返回）。
- **`--check`**：只做预处理/解析/类型检查，不写输出文件（可接 CI 门禁）。

### 内建
- `file_append(path, data)`（NAT 49，追加写，成功 1 / 失败 0）；`NAT_COUNT` 增至 50。

### 测试
- 新增 `preproc_ifdef`、`preproc_inc2`（重复 include 的 include-once）、`file_io` 用例，
  `scope` 用例加入块内字符串 + `gc()` 回归（共 61 项测试通过）。

## v1.5.0

名字绑定与签名检查：修掉 3 条 P0（str_append 失效、函数签名的参数/返回类型不查、全局 string 数组当 int 数组）+ 词法块作用域。

### 修复（P0）
- **`str_append(v, x)` 语句形式不再静默失效**：v1.3.0 字面量 copy-on-write 之后，`str_append(s, "x")`
  被丢弃返回值时 `s` 不变（循环 20 万次长度仍为 0）。现在编译器在第一个实参是可变 `string` 变量时，
  把调用结果写回该变量（`DUP` + `STORE/GSTORE`），语义与 `s += x` 一致；非变量实参仍返回新串。
- **函数实参 / 返回值类型检查**：`Func` 记录形参类型，调用点逐个实参校验（`type mismatch in argument N of 'f'`）；
  `return` 按当前函数返回类型校验（`type mismatch in return`），字符串函数 `return;` 无值也报错。
  此前 `int f(){ return "s"; }` 会把句柄当整数打印、`string f(){ return 5; }` 会段错误。
- **全局 `string g[N]`**：类型记为 `strings`（元素为 `string`），不再被当成整数数组；
  `g[i] = "x"`、`print_str(g[i])` 正常。重复定义全局变量报 `redefinition of global variable`。

### 词法作用域
- `{ ... }` 块与 `for` 语句引入词法作用域：内层同名变量遮蔽外层、离开块后外层原值不变；
  同作用域重复定义局部变量（含与形参同名）报 `redefinition of local variable`。

### 文档
- 更新递归上限说明（2000 帧含 `__init__`/`main` 两帧，用户函数最多嵌套 1998 层）、
  `str_append` 写回语义、块作用域与签名检查、全局字符串数组。

### 测试
- 新增 `tests/cases/scope.cy`（块遮蔽 / for 作用域 / 全局 string 数组）与 `tests/cases/str_append_stmt.cy`；
  新增错误用例 `redef_local`、`redef_global`、`ret_type`、`arg_type`（共 58 项测试）。

## v1.4.0

命令行工具档补全：源码行号诊断、字符串比较运算符、排序与目录/时间类内建。

### 诊断
- **CYB v2 行号表**：每个函数新增 `pc -> 源码行` 表（`cyanc` 在每个语句起始记录，`cyanas` 写空表），
  字节码格式版本升为 2（v1 文件会被 `unsupported version 1` 拒绝）。
- **trap 位置带行号**：`cyan: runtime error: division by zero (in f, line 4, pc 16)`。
  解释器在安全点前写入 `pc` 并用当前函数行号表查出源码行；AOT 在生成代码的内联 trap 分支/原生调用点
  直接写入 函数名+pc+行号；JIT 在慢路径（除零、越界、负数组长度）与原生调用点记录函数名+pc+行号。
  所有这些写入只出现在冷路径/极少分支上，热路径零额外开销（AOT `fib(32)` 保持在毫秒级，
  AOT 数组访问还因内联边界检查快路径而更快）。

### 语言
- **字符串关系运算符**：`< <= > >=` 支持 `string`（按字节字典序，等价于 `str_cmp(a, b)` 与 0 比较），
  与整数比较混用仍是编译期错误。

### 标准内建（NAT 42–48，`NAT_COUNT` 增至 49）
- `arr_sort(a)`（整数数组原地升序，Shell 排序）、`str_sort(a)`（字符串数组按内容排序）
- `list_dir(path)`（返回条目名 `strings`，不含 `.`/`..`）、`make_dir(path)`、`remove_file(path)`、
  `remove_dir(path)`、`cwd()`

### 测试
- 新增 `tests/cases/str_cmp_ops.cy` 与 `tests/cases/stdlib_ops.cy`（排序 / 目录操作 / cwd），共 52 项测试通过。

## v1.3.0

正确性修复（静默算错类 P0）+ 诊断增强 + 小内建补充：

### 静默算错修复（三后端一致）
- **`s[i]` 对 `string` 标量不再读乱码**：`cyanc` 类型检查原先只区分 `strings` 与整数数组，
  把 `string` 标量当整数数组发 `OP_ALOAD`。现在 `s[i]`（读/写/`++`）在编译期报错
  `cannot index string variable 's' with [] (use char_at(s, i))`。
- **字符串字面量只读**：字面量存放在常量池并被所有出现共享，原先 `s = "KEY"; s += "x"`
  会原地改写常量池，导致全文所有 `"KEY"` 变成 `"KEYx"`。现在 `CStr` 增加 `ro` 标记，字面量
  首次 `+=`/`str_append` 先复制为独立可变副本（copy-on-write），常量池不再被改写；
  非字面量字符串的共享可变语义不变（`a = b; a += "x"` 仍同时改 `b`）。
- **字符串字面量不再静默截断**：超 255 字节、内嵌 NUL（`\0` / `\x00`）、未知转义（如 `\q`）、
  非法 `\x` 均改为编译期错误（`string literal too long` / `NUL byte in string literal` /
  `unknown escape sequence` / `invalid \x escape`）；全局字符串初始化同样检查长度。
- **`\xHH` 在字符串字面量里正确解码**（原先降级成 `x` + 两个十六进制字符）；
  字符串新增 `\r`、`\'` 转义。

### 运行时诊断
- trap 消息带位置：`cyan: runtime error: <原因> (in <函数名>, pc <字节码偏移>)`。
  解释器在除零/取模零/越界/负数组长度/调用处记录 `pc`，AOT 在生成代码中写入函数名与 `pc`，
  JIT 在函数序言记录函数名（原生栈帧没有字节码 pc）。

### 新增内建
- `srand(seed)`（NAT 40，为 `rand()` 播种，同 seed 序列可复现）与 `time()`（NAT 41，Unix 秒级
  时间戳）；`NAT_COUNT` 增至 42。

### GC 精确根与测试
- `cyanvm` 解释器的 GC 根区域按实际活跃范围登记（局部变量只扫前 `nlocals` 槽、求值栈只扫前 `sp`
  槽，调用/`OP_CALLN`/`OP_NEWARR` 前 `VM_GC_SYNC` 刷新）；JIT 与 AOT 仍以机器栈/寄存器保守扫描为根。
- 新增 `tests/cases/gc_stress.cy`（递归帧局部字符串/数组跨多轮自动 GC 存活），
  `tests/cases/str_alias.cy` 扩展字面量只读断言；新增 `str_escapes` / `rand_seed` 用例与
  `str_index` / `str_too_long` / `str_nul` / `bad_escape` / `main_params` 编译期错误用例（共 50 项测试通过）。
- `int main(int argc)` 现在编译期报错 `main must not take parameters (use arg_count()/arg_get(i))`（原先会生成坏字节码）。

## v1.2.0

内存管理 + JIT 调用性能更新：

### 内存管理（GC）
- **自动内存回收**：运行时新增保守 mark/sweep 垃圾回收器，统一管理字符串缓冲区与数组
  （`rt_newarr` 分配的数组数据）；回收触发阈值随存活字节自适应（初始 8 MiB，每次回收后
  调为 `max(存活字节 × 2, 8 MiB)`）。
- 根集合：解释器 / JIT / AOT 的局部槽位与求值栈、全局变量、常量表，以及对 C 栈和
  callee-saved 寄存器（x86_64 / AArch64）的保守扫描。
- 新增内建 **`gc()`**（原生编号 39）：立即回收并返回本次释放的对象数；三后端语义一致
  （由于保守扫描，返回数值可能不同，测试只断言 `>0`）。
- 解释器 / JIT 帧改为使用导出根表的内联宏注册（无每调用额外函数调用开销）；
  AOT 在 `OP_NEWARR` / `OP_CALLN` 后插入 `cyanrt_gc_poll()`。
- 新增 `tests/cases/gc.cy`（字符串大量分配回收、数组/字符串数组在回收后仍存活可用）；
  全部 42 项测试在 x86_64 与 aarch64(QEMU) 上通过。百万次字符串拼接循环（约 200 万对象）
  在三后端均约 0.23–0.26 s 完成、峰值 RSS 约 22 MiB（内存有界）。

### JIT 性能
- **x86_64 / AArch64 JIT 重写调用路径**：每帧的局部槽位与求值栈直接分配在原生栈上，
  JIT 到 JIT 的调用变为普通原生 `call` / `blr`（通过 `ctx->cache[fi]` 间接调用），
  不再经过 C helper 和堆帧分配；帧深度检查在函数序言内联完成。
- 解释器/JIT 帧不再需要堆池分配与 GC 根表 push/pop，栈上的局部值被保守栈扫描直接发现。
- 首个（尚未编译）函数调用走慢路径编译并缓存；后续调用为直接机器码调用。
- 基准结果（x86_64，best of 3）：`fib(32)` JIT 0.153 s → **0.024 s**（解释器 0.158 s，
  AOT 0.010 s）；10M 次简单函数调用 JIT 0.228 s → **0.050 s**（解释器 0.395 s，AOT 0.005 s）。
  AArch64（QEMU）下同一调用基准 JIT 约 0.45 s，解释器约 7.7 s。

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
