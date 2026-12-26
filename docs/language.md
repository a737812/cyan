# Cyan 语言参考（v1.0）

Cyan 是静态类型、面向过程的编译型语言：源码（`.cy`）由 `cyanc` 一次性编译为字节码（`.cyb`），
不依赖运行时类型信息。所有值在运行时都是 64 位有符号整数或 64 位句柄（字符串指针、数组指针）。
类型在编译期静态检查，用于捕获错误并选择正确的操作（如 `+` 对字符串是拼接）。

## 1. 词法

- 标识符：`[A-Za-z_][A-Za-z0-9_]*`
- 关键字：`int string strings void bool const static if else while for do switch case default return break continue true false struct double list try catch namespace enum`
- 整数字面量：十进制、十六进制 `0x1F`（大小写均可）；表示范围为完整 64 位整数
  （十进制最大 `9223372036854775807`，十六进制最多 16 位并按 64 位补码解释，如 `0xFFFFFFFFFFFFFFFF` = `-1`）
- 字符字面量：`'A'`、`'\n'`、`'\t'`、`'\r'`、`'\0'`、`'\\'`、`'\''`、`'\"'`、`'\xHH'`（值为字符码，即 `int`）
- 字符串字面量：`"..."`，支持 `\n \t \r \\ \" \' \xHH` 转义；最长 255 字节。
  内嵌 NUL（`\0` / `\x00`）、超长字面量、未知转义（如 `\q`）与非法 `\x` 均为编译期错误（需要 NUL 用 `chr(0)`）
- 注释：`// 行注释`、`/* 块注释 */`
- 运算符与标点：
  `+ - * / % & | ^ ~ << >> == != < <= > >= && || ! = ? :`
  `+= -= *= /= %= &= |= ^= <<= >>= ++ --`
  `( ) { } [ ] ; ,`

## 2. 预处理器

`cyanc` 在词法分析前运行一个按行处理的预处理器：

| 指令 | 说明 |
|---|---|
| `#include "path"` | 包含另一个文件（最多嵌套 16 层）：先在当前文件目录找，找不到再依次搜索 `cyanc -I <dir>` 指定的目录。同一解析路径只展开一次（include-once），重复 `#include` 安全 |
| `#define NAME VALUE` | 定义对象式宏（VALUE 为当行剩余文本，可为空）；后续行中完整标识符会被替换，最多 8 轮展开 |
| `#undef NAME` | 删除宏 |
| `#ifdef NAME` / `#ifndef NAME` / `#else` / `#endif` | 条件编译（可嵌套 32 层）；未激活分支里的指令与代码被忽略 |
| `#error msg...` | 立即报错退出 |
| `#pragma ...` | 忽略 |

宏替换不会作用于字符串/字符字面量与注释内部。未识别的指令会报错。
`cyanc --lib file.cy` 可把没有 `main` 的文件编译为库单元（`__init__` 只执行全局初始化）；
`cyanc --check file.cy` 只做解析/类型检查不写输出；`cyanc -I dir` 可重复指定包含目录。
所有编译诊断均输出原始文件的 `path:line: error: ...`（包括 `#include` 展开的代码）。

## 3. 类型

| 类型 | 说明 |
|---|---|
| `int` | 64 位有符号整数（`OP_PUSH` 压入 i32 立即数；超出 i32 的常量由编译器用多条移位/加法指令拼出） |
| `double` | 64 位 IEEE-754 双精度浮点（值仍占一个 64 位槽）。字面量形如 `1.5`、`0.25`、`1.0e3`、`1e3`、`2.5e-1`；运算 + - * / 与比较 < <= > >= == !=（不新增指令，全部由 CALLN 原生辅助实现）；**算术不允许与 `int` 混用**（需显式 `to_double(i)` / `double_to_int(x)`）；`double a[N]` 数组、`double a[] = {…}` 初始化、下标读写与复合赋值均可用 |
| `bool` | `int` 的别名；`true` = 1，`false` = 0 |
| `string` | 共享、**可变**的堆字符串缓冲区句柄：`+=` 原地追加（摊还 O(1)），`+` 新建字符串，`==`/`!=` 按内容比较；赋值共享同一缓冲区，需要独立副本用 `str_copy(s)`。**字符串字面量是只读的**（常量池共享）：对字面量（或仍指向字面量的别名）首次 `+=` 会先复制为独立可变副本，字面量本身不会被改写。`s[i]` 读字符码（越界 -1），`s[i] = code` / `s[i] += n` 原地修改（字面量先复制为可变副本，返回新句柄写回变量） |
| `strings` | 字符串数组（由 `str_split` 返回，`a[i]` 的类型是 `string`） |
| `list` | **动态数组**（可增长，元素是任意 64 位槽）。`list xs;` 即空表；`xs[i]` 读、`xs[i] = v` 写；增长自动扩容句柄不变；元素由 GC 追踪 |
| `Name arr[N]` | **结构体数组**（局部与全局，`N` 为 1..1024 常量表达式）：元素自动构造；`Name arr[N] = {e1, e2}` / `= {…}` 初始化器（元素按值复制）；`arr[i].f` 读写（含 `+=`、`++/--`）；可作 `Name arr[]` 函数参数 |
| `int name[N]` | 局部/全局整数数组，长度 `N` 为编译期常量表达式（字面量、`const int`、`enum` 值、算术表达式）；支持 `int a[N] = {1,2,3}` 与 `int a[] = {…}`（元素可为任意表达式）；`arr_len(a)` 取长度；越界 trap（见 §9） |
| `string name[N]` | 局部字符串数组（类型记为 `strings`，`a[i]` 为 `string`） |
| `struct Name { type field; ... };` | 结构体（顶层声明，最多 32 个字段）：字段类型可为 `int` / `double` / `string` / `list` / 另一结构体（按值嵌套）/ 指针；`Name x;` 自动构造（`list` 字段自动空表、嵌套结构体字段自动递归构造）；`a.b.c` 与 `p->b.c` 嵌套字段读写；**赋值/初始化复制对象**（`P b = a;`、`b = a;`、`c.db = db`） |
| `T *p` 指针 | 指向 `int` / `string` / 结构体（`Pt *p`）的指针；`&x` 取变量地址（局部/全局），`*p` 读写，`p->f` 访问结构体字段。指针与结构体块由 GC 统一管理（不移动） |
| `void` | 仅用于函数返回类型 |

变量声明：

```c
int a = 1, b, c = 2;
const int LIMIT = 10;   // const 变量只读：重新赋值/++/-- 为编译错误
string s = "hi";
strings parts = str_split(s, "");
int arr[16];
string names[4];
```

全局变量（及全局数组）只能以常量初始化：整数的字面量/`true`/`false`（可带 `-`），浮点字面量（可带 `-`），字符串字面量。
全局数组声明如 `int table[8];`（元素初始为 0）。

## 4. 表达式与运算符

优先级从高到低（与 C 一致）：

1. 基本表达式：字面量、标识符、`f(...)` 调用、`a[i]`、`x.f`、`p->f`、`( expr )`
2. 一元：`-x` `!x` `~x` `&x`（取变量地址） `*p`（解引用）
3. `* / %`
4. `+ -`（两侧均为 `string` 时 `+` 为字符串拼接；两侧均为 `double` 时为浮点加减）
5. `<< >>`（移位量取低 6 位，`>>` 为算术右移）
6. `< <= > >=`（整数按数值；两侧均为 `double` 时按浮点比较；两侧均为 `string` 时按字节字典序，等价于 `str_cmp(a,b)` 与 0 比较）
7. `== !=`（两侧均为字符串时调用 `str_eq`）
8. `&`，9. `^`，10. `|`
11. `&&`，12. `||`（短路求值，结果为 0/1）
13. `cond ? a : b`（右结合；两分支类型必须一致）
14. 赋值与复合赋值（仅作为语句或 `for` 的步进表达式）

注意：赋值不是表达式（`if (x = 1)` 不合法，需写 `x = 1;`）。
结构体字段与指针解引用可作为赋值目标：`x.f = e`、`x.f += e`、`x.f++`、`p->f = e`、`*p = e`、`*p += e`；
支持 `&x.f` 取字段地址（等价于 `&x` + 字段偏移）、结构体数组与指针运算。

## 5. 语句

```c
{ ... }                               // 块
int x = 1;                            // 声明（支持逗号分隔多个声明符）
if (c) s1 else s2                     // else if 即普通的嵌套 if
while (c) s
do s while (c);
for (init; cond; step) s              // init: 声明或赋值/表达式；三者都可省略，cond 省略恒为真
switch (expr) { case C: ... default: ... }   // C 为整数常量（可负）；贯穿语义；每个 switch 最多 128 个 case
return [expr];                        // 省略返回值时为 0
break;                                // 跳出最内层循环或 switch
continue;                             // 跳至最内层循环的下一轮（会跳过 switch 层）
x = expr;  x op= expr;  a[i] = expr;  a[i] op= expr;
x++;  ++x;  x--;  --x;  a[i]++;  ++a[i];  ...
```

`switch` 细节：表达式求值一次后与各 `case` 值比较，匹配则跳转到对应 `case` 标签处顺序执行（不隐式 `break`），
无匹配且有 `default` 则跳到 `default`，没有 `default` 则跳到 switch 结束。重复的 `case` 值或重复的 `default`
会被编译器拒绝。

### 5.1 可恢复错误处理（`try` / `catch` / `throw`）

```c
try {
    string s = file_read("/no/such/file");   // 失败：设置 pending error 并返回 ""
    print(s);
} catch (e) {                                 // e 是 string（也可省略成 catch { ... }）
    print("failed: " + e);
}
```
- **可恢复错误**与 fatal trap 分开：`throw(msg)` 以及失败的 I/O 内建（`file_read` / `file_write` / `file_append` / `make_dir` / `remove_file` / `remove_dir`，失败时设置错误并各自返回 `""`/`0`）会设置一个 pending error（`err_get()` 为 1，`err_msg()` 为消息字符串）。
- **`throw(msg)` 立即中止当前函数**：在 try 体内直接跳到 catch（跳过当前语句剩余部分）；不在 try 体内则立即从当前函数返回（返回值类型的零值/空串），所以 `if (bad) throw("x"); return parse(s);` 不会执行 `parse(s)`。被调函数 throw 后，调用方在下一次检查点（try 体内：紧跟在函数调用/内建调用返回之后；以及每条语句之后）跳到 catch。
- `try { ... } catch (e) { ... }`：try 体内每次调用返回后与**每条语句执行后**都由编译器插入 `err_get()` 检查，若有 pending error 立即跳到 catch；`e` 收到 `err_msg()` 的字符串，随后错误被清除（`err_clear()`）。try 块入口会先清除之前遗留的错误状态。
- catch 变量 `e` 的作用域限于 catch 块；可嵌套（最多 16 层 try）。
- 没有 try 包裹时，pending error 仍然设置，可用 `err_get()` / `err_msg()` / `err_clear()` 手动检查与清除（错误码风格）。
- **未捕获的 throw / 未清除的 pending error**：`main` 返回后若错误仍处于待处理状态，运行时打印 `cyan: uncaught error: <消息>` 到 stderr 并以退出码 **1** 结束（VM / JIT / AOT 一致；不再静默返回 0）。
- 注意：**fatal trap 仍然终止程序**（除零、数组越界、空指针、递归过深等，见 §9，退出码 70），不会被 catch 捕获。

### 5.2 FFI（C ABI 动态调用）

```c
int h = ffi_open("");                      // 主程序/全局符号（或 "libm.so.6" 等）
int fn = ffi_sym(h, "strlen");
int cs = ffi_to_cstr("hello");
print(ffi_call(fn, cs));                   // 5
ffi_free(cs);
```
```c
// 混合参数 + 浮点返回 + 可变参数（printf 类）
int h = ffi_open("");
int printfp = ffi_sym(h, "printf");
ffi_invoke(printfp, "[%d] %s %.2f\n", 7, "str", 3.14159);   // 返回 int
int lb = ffi_open("libm.so.6");
double p = ffi_invoke_d(ffi_sym(lb, "pow"), 2.0, 10.0);    // 返回 double（1024.0）
```
- `ffi_invoke(fn, args...)` / `ffi_invoke_d(fn, args...)`：动态调用任意 C 函数，实参可为 `int`/指针、`string`（自动转 `char*`）、`double`，最多 6 个整数/指针 + 8 个浮点寄存器参数；**支持可变参数函数**（x86_64 SysV 需要 `%al`=向量寄存器个数，运行时用汇编 trampoline 设置；AArch64 按 AAPCS64 独立分配 GP/FP 寄存器）。`ffi_invoke` 取 int/指针返回值，`ffi_invoke_d` 取 `double` 返回值。
- `ffi_call(fn [, a1..a6])`：快路径，纯整数/指针实参（≤6）与整数/指针返回值；`ffi_call_i32` 用于返回 C `int`（32 位）的函数（符号扩展，`strcmp` 等返回负数时正确）。
- 失败（`dlopen`/`dlsym` 找不到）不 trap，而是设置 pending error，`ffi_err()` 取消息（也可配合 `try/catch`）。
- AOT 产物以动态链接方式调用系统 libc（glibc ≥ 2.34 / musl 均自带 `dlopen`）。

### 5.3 图形界面（`gui_*` 即时模式）

```c
int main() {
    if (gui_open("My App", 640, 480) == 0) {
        print("no display available");
        return 0;
    }
    string name = "";
    int volume = 50;
    int flags = 1;
    for (int frame = 0; frame < 100000; frame++) {
        gui_clear(0x1e1e2e);
        gui_rect(40, 40, 120, 60, 0xe06c75);
        gui_rect_line(40, 40, 120, 60, 0xffffff);
        gui_line(180, 70, 320, 70, 0x98c379);
        gui_circle(400, 130, 36, 0x61afef);
        gui_circle_line(400, 130, 36, 0xffffff);
        gui_ellipse(500, 130, 50, 24, 0xc678dd);
        gui_triangle(40, 130, 120, 130, 80, 200, 0xe5c07b);
        gui_text(40, 220, "Hello from Cyan!", 0xffffff);
        gui_text_ex(40, 240, "scaled text", 0x61afef, 2);   // 字号 2 倍
        int tw = gui_text_width("Hello", 1);
        int th = gui_text_height(1);
        if (gui_button(40, 280, 120, 32, "Click me") == 1) {
            print("clicked");
        }
        flags = gui_checkbox(180, 286, "Enable", flags);
        volume = gui_slider(300, 286, 180, volume, 100);
        name = gui_input(40, 330, 240, 28, name);
        if (gui_key_pressed(27)) break;        // Esc 退出
        gui_flush();
        if (gui_poll() == 1) break;            // 窗口被关闭
        sleep_ms(16);
    }
    gui_close();
    return 0;
}
```

即时模式：每帧先 `gui_poll()` 取输入，再调用绘制函数，最后 `gui_flush()` 呈现。坐标原点在左上角、单位为像素，颜色为 `0xRRGGBB`。

**绘制**

| 函数 | 说明 |
| --- | --- |
| `gui_clear(color)` | 用颜色清空整个窗口 |
| `gui_pixel(x, y, color)` | 画一个像素点 |
| `gui_rect(x, y, w, h, color)` | 填充矩形 |
| `gui_rect_line(x, y, w, h, color)` | 矩形边框 |
| `gui_line(x1, y1, x2, y2, color)` | 直线 |
| `gui_circle(cx, cy, r, color)` | 填充圆 |
| `gui_circle_line(cx, cy, r, color)` | 圆边框 |
| `gui_ellipse(cx, cy, rx, ry, color)` | 填充椭圆 |
| `gui_ellipse_line(cx, cy, rx, ry, color)` | 椭圆边框 |
| `gui_triangle(x1, y1, x2, y2, x3, y3, color)` | 填充三角形 |
| `gui_text(x, y, str, color)` | 以默认字号（12px）绘制文本 |
| `gui_text_ex(x, y, str, color, size)` | 按字号倍率 `size`（1–32，1 为默认 12px）绘制文本 |
| `gui_text_width(str, size)` | 返回文本像素宽度估算值（每个字节 `6 * size` 像素） |
| `gui_text_height(size)` | 返回文本像素高度 `12 * size` |
| `gui_flush()` | 提交并显示本帧绘制 |

**窗口**

| 函数 | 返回值 | 说明 |
| --- | --- | --- |
| `gui_open(title, w, h)` | int | 打开窗口（宽高默认 320×240），成功返回 1；无显示环境返回 0 |
| `gui_close()` | int | 关闭窗口并释放资源，返回 0 |
| `gui_poll()` | int | 处理全部待处理事件并开启新一帧的输入状态；窗口被关闭返回 1 |
| `gui_width()` / `gui_height()` | int | 当前客户区宽高（随窗口缩放实时更新；未打开时为 0） |
| `gui_set_title(str)` | int | 更新窗口标题 |
| `gui_set_size(w, h)` | int | 调整客户区尺寸 |
| `gui_fullscreen(on)` | int | 切换全屏（`on` 非 0 进入、0 退出） |
| `gui_resized()` | int | 本帧窗口尺寸发生变化返回 1（`ConfigureNotify` / `WM_SIZE` / 视图 bounds 触发） |
| `gui_focused()` | int | 窗口当前拥有键盘焦点返回 1 |
| `gui_focus_gained()` | int | 本帧获得焦点返回 1 |
| `gui_focus_lost()` | int | 本帧失去焦点返回 1 |
| `gui_alert(title, msg)` | int | 原生消息框（Linux 下以后台分离方式弹出 `xmessage`/`zenity`，立即返回） |

**输入事件**

| 函数 | 说明 |
| --- | --- |
| `gui_mouse_x()` / `gui_mouse_y()` | 鼠标在客户区内的坐标 |
| `gui_mouse_down(button)` | 1 表示按键当前被按住；`button`：1 左键、2 中键、3 右键 |
| `gui_mouse_pressed(button)` | 本帧内刚按下返回 1 |
| `gui_mouse_released(button)` | 本帧内刚释放返回 1 |
| `gui_mouse_wheel()` | 本帧滚轮增量（向上为正、向下为负） |
| `gui_key()` | 本帧最后输入的字符编码（ASCII），无输入为 0 |
| `gui_key_pressed(code)` | 本帧内该键刚按下返回 1 |
| `gui_key_down(code)` | 该键当前被按住返回 1 |

按键编码：可打印字符使用其 ASCII 码（字母不区分大小写）；`8` Backspace、`9` Tab、`13` Enter、`27` Esc、`127` Delete；方向键 `1001` 左 / `1002` 上 / `1003` 右 / `1004` 下；修饰键 `1005` Shift / `1006` Ctrl / `1007` Alt；`1008` Home、`1009` End、`1010` PageUp、`1011` PageDown；功能键 `1020`–`1031` 对应 F1–F12。

**剪贴板**

| 函数 | 说明 |
| --- | --- |
| `gui_clipboard_set(str)` | 写入系统剪贴板文本，成功返回 1 |
| `gui_clipboard_get()` | 读取系统剪贴板文本，失败或为空返回 `""` |

**基础控件**（全部返回新状态/事件，由调用方保存状态）

| 函数 | 说明 |
| --- | --- |
| `gui_button(x, y, w, h, label)` | 绘制按钮，本帧被点击返回 1 |
| `gui_checkbox(x, y, label, checked)` | 绘制复选框并返回新的勾选状态（0/1） |
| `gui_slider(x, y, w, value, maxval)` | 绘制水平滑块并返回新值（0–`maxval`）；按下/拖动轨道时随鼠标位置更新 |
| `gui_input(x, y, w, h, text)` | 绘制文本框并返回编辑后的字符串；点击框内获得焦点，支持字符输入与 Backspace |

**平台与实现**

- 运行时动态绑定系统库，编译期不需要系统头文件，VM / JIT / AOT 三后端行为一致：Linux/BSD/Android 经 `dlopen("libX11.so.6")` 绑定 X11（绘图、键鼠/滚轮/窗口缩放/关闭事件、X11 选区剪贴板、EWMH 全屏）；Windows 绑定 `user32.dll`/`gdi32.dll`/`kernel32.dll`（GDI 绘制、窗口消息键鼠事件、`MessageBoxA`、剪贴板）；macOS 通过动态 Objective-C 运行时绑定 Cocoa/AppKit（窗口、`NSView` 显示列表绘制、`NSEvent` 事件、`NSPasteboard` 剪贴板）以及 CoreFoundation 消息框。
- 无显示环境（如未设置 `DISPLAY`）下 `gui_open` 返回 0，其余绘制与控件调用是空操作，查询函数返回 0 或 `""`，便于脚本与 CI 直接运行。
- 文本绘制完整支持 UTF-8（中文等任意 Unicode 文本）：Linux 通过 `dlopen("libXft.so.2")` 使用 Xft + fontconfig 渲染（含抗锯齿与 CJK 字体回退，缺少 Xft 时回退核心 X11 字体）；Windows 用 `MultiByteToWideChar(CP_UTF8)` + `TextOutW` 与 `CreateFontA("Microsoft YaHei")`；macOS 用 `NSString stringWithUTF8String:` + `NSFont`/前景色属性。`gui_text_ex` 的字号倍率在三平台均有效（Xft 像素字号 / `CreateFontA` / `NSFont systemFontOfSize:`），`gui_text_width` 按 UTF-8 码点估算（ASCII 每字节 `6 * size`，多字节字符 `12 * size`），与 `gui_text_height` 一起用于居中与布局。
- 输入与窗口事件：X11 选择 `KeyPress/KeyRelease/ButtonPress/ButtonRelease/PointerMotion/Exposure/StructureNotify/FocusChange`；Windows 在窗口过程处理键盘、鼠标、滚轮、尺寸、焦点消息；macOS 轮询 `NSEvent` 并回送 `sendEvent:` 后查询 `isKeyWindow` 与视图 `bounds`。
- 测试：`tests/cases/gui_api.cy`（无显示环境基础调用全部返回 0）与 `tests/cases/gui_full.cy`（覆盖全部新增绘制、输入、剪贴板、控件与窗口函数的无显示行为），以及可运行示例 `examples/gui_demo.cy`。

## 6. 赋值与自增

- 简单赋值要求两侧类型一致（`strings` 与 `string` 之间在取用 `str_split` 结果时允许自动切换）。
- `const` 变量（局部或全局）只允许初始化，之后再赋值 / 复合赋值 / `++` / `--` 都会编译报错。
- 复合赋值：`+= -= *= /= %= &= |= ^= <<= >>=`；
  `string += string` 原地追加（`str_append` 语义，别名可见，摊还 O(1)）；其余运算只接受整数。
- 自增/自减：`x++`、`++x`、`x--`、`--x`，可作用于变量与数组元素（`a[i]++`）；
  它们只作为语句与 `for` 步进表达式使用，不参与一般表达式求值。

## 7. 函数

```c
int add(int a, int b) { return a + b; }
void hello(void) { print("hi"); }
bool is_even(int n) { return n % 2 == 0; }
int sum(int a[], int n) { /* 数组形参：int a[] 或 int a[N] 均可 */ }
int total(string names[], int n) { /* string a[] 形参是 strings 数组 */ }
```

- 函数可先调用后定义（支持相互递归）。
- 参数按声明顺序传入，编译期检查参数个数；没有重载与可变参数。
- 未写 `return` 的函数返回值默认为 0。
- 必须定义 `main`；程序的返回值是 `main` 的低 8 位。
- 数组形参：`int a[]` / `int a[N]`（数组句柄，`a[i]` 为 `int`）、`string a[]`（`strings` 数组，`a[i]` 为 `string`）；
  也支持 C 风格空参数表 `f(void)`。

## 7.1 命名空间 `namespace`

```c
namespace liba {
    int helper(int x) { return x + 1; }
    const int K = 10;
    struct Point { int x; int y; };
    int g;
    int bump() { g++; return g; }
}
namespace libb {
    int helper(int x) { return x * 10; }
}
int main() {
    print(liba::helper(5));   // 6
    print(libb::helper(5));   // 50
    print(liba::K);           // 10
    liba::Point p;            // 限定结构体类型
    print(liba::bump());
}
```
- 顶层 `namespace Name { ... }` 内可放函数、结构体、全局变量（常量/普通）；它们的内部名字自动变为 `Name::name`，因此不同命名空间里的同名 `helper`、同名 `Point` 可以共存；同名的多个 `namespace Name { ... }` 块会合并到同一命名空间。
- 引用：`Name::name`（函数调用、全局常量读取、结构体类型、`&obj` 等）。同一命名空间块内，**未限定名优先解析为本命名空间成员**（结构体、函数、全局变量查找都会回退到当前命名空间），找不到时再按全局名查找；局部变量始终遮蔽同名成员。
- `struct` 名在命名空间内定义后，全局作用域必须用 `Name::Struct`；在块内可直接写 `Struct`。
- 嵌套命名空间：`namespace a { namespace b { ... } }` 内成员名 `a::b::name`；支持三级及以上 `a::b::c::f()`；限定全局变量的读写与复合赋值/自增（`liba::g = 5`、`liba::g += 2`、`liba::g++`）。

## 8. 内建函数

`print(x)` 是多态的：`x` 为 `string` 打印字符串加换行，为 `int` 打印十进制整数加换行，为 `double` 用 `%.15g` 打印并换行。
`arr_len(a)` 返回数组长度。

| 函数 | 返回 | 说明 |
|---|---|---|
| `print_int(x)` / `print_str(s)` / `print_double(x)` | int | 打印整数/字符串/浮点（`%.15g`）并换行（返回 0） |
| `to_double(i)` | double | 整数转浮点 |
| `list_new()` | list | 新建空 list（等价于 `list xs;`） |
| `list_push(xs, v)` | int | 追加元素，返回新长度 |
| `list_pop(xs)` | int | 弹出末尾元素（空表 trap） |
| `list_get(xs, i)` / `list_get_str(xs, i)` | int / string | 读第 i 个元素（越界 trap）；字符串元素用 `list_get_str` |
| `list_set(xs, i, v)` | int | 写第 i 个元素（越界 trap） |
| `list_len(xs)` | int | 元素个数 |
| `list_insert(xs, i, v)` | int | 在 i 处插入（0..len），返回新长度 |
| `list_remove(xs, i)` | int | 删除第 i 个并返回它 |
| `list_clear(xs)` / `list_reverse(xs)` / `list_sort(xs)` | int | 清空 / 反转 / 升序排序（按有符号 64 位比较） |
| `list_contains(xs, v)` | int | 是否包含（按原始槽值比较，0/1） |
| `list_join(xs, sep)` | string | 把字符串元素用 sep 连接 |
| `list_clone(xs)` | list | 浅拷贝 |
| `throw(msg)` | int | 设置 pending error（`msg` 为 string），返回 0；由 try/catch 捕获 |
| `err_get()` | int | 是否有 pending error（0/1） |
| `err_msg()` | string | pending error 的消息（无错误时为空串） |
| `err_clear()` | int | 清除 pending error，返回 0 |
| `ffi_open(path)` | int | `dlopen`：打开动态库，返回句柄（`path` 为 `""` 时打开主程序/全局符号表；失败返回 0 并设置 pending error，消息见 `ffi_err()`） |
| `ffi_sym(handle, name)` | int | `dlsym`：取符号地址（失败返回 0 并设置 error） |
| `ffi_call(fn [, a1..a6])` | int | 调用 C 函数：最多 6 个整数/指针实参，返回整数/指针；缺省实参按 0 填 |
| `ffi_call_i32(fn [, a1..a6])` | int | 同上，但函数返回 C 的 32 位 `int`（正确符号扩展，负数可用） |
| `ffi_to_cstr(s)` | int | 把 Cyan 字符串复制成 NUL 结尾的 C 缓冲（`malloc`，用完 `ffi_free`） |
| `ffi_from_cstr(p)` | string | 把 C 字符串（`char *`）复制成 Cyan 字符串（NULL 返回空串） |
| `ffi_free(p)` | int | 释放 `ffi_to_cstr` 分配的缓冲 |
| `gui_open(title, w, h)` | int | 打开一个窗口（Linux/BSD/Android：X11，经 `dlopen("libX11.so.6")`；Windows：user32/gdi32；macOS：Cocoa，经动态 Objective-C 运行时），成功返回 1，无显示环境返回 0 |
| `gui_poll()` | int | 处理事件；用户关闭窗口时返回 1，否则 0 |
| `gui_clear(color)` | int | 用颜色填满窗口（0xRRGGBB） |
| `gui_rect(x, y, w, h, color)` | int | 填充矩形 |
| `gui_text(x, y, s, color)` | int | 在 (x, y) 画一行文本（X11 用默认字体） |
| `gui_flush()` | int | 提交绘制并刷新（X11 XFlush） |
| `gui_close()` | int | 关闭窗口并释放资源 |
| `gui_alert(title, msg)` | int | 原生消息框（Windows MessageBoxA / macOS CFUserNotification / Linux xmessage 或 zenity） |
| `double_to_int(x)` | int | 浮点向零截断为整数 |
| `puts(s)` | int | 打印字符串，不换行 |
| `format(fmt, ...)` | string | 按 printf 风格格式化：`%d %i %u %x %X %o %c %s %f %F %e %E %g %G %p %%`，支持标志 `- + 空格 # 0`、字段宽度（数字或 `*`）与精度（`.N` 或 `.*`），如 `%.2f`、`%-10s`、`%05d`；`*` 会从实参列表多消耗一个 int |
| `read_line()` | string | 从标准输入读一行（去掉行尾换行；EOF 返回空串并置 `eof()` 为 1） |
| `eof()` | int | 最近一次 `read_line()` 是否已到输入末尾（区分 EOF 与空行） |
| `str_len(s)` | int | 字节长度 |
| `str_concat(a, b)` | string | 拼接（等价于 `a + b`） |
| `str_eq(a, b)` | int | 相等返回 1 |
| `str_cmp(a, b)` | int | 字典序比较：-1 / 0 / 1 |
| `str_sub(s, pos, len)` | string | 子串（越界自动截断） |
| `str_find(s, needle)` | int | 首次出现下标，未找到为 -1；空串返回 0 |
| `str_upper(s)` / `str_lower(s)` | string | ASCII 大小写转换 |
| `str_replace(s, from, to)` | string | 替换所有出现 |
| `str_append(a, b)` | string | 把 `b` 追加到 `a` 并返回结果（等价 `a += b`；摊还 O(1)）。当第一个实参是可变 `string` 变量时，编译器会把结果写回该变量（因此 `str_append(s, "x");` 作为语句也生效，即使 `s` 仍指向字面量）；否则返回新串 |
| `str_copy(s)` | string | 返回一份独立副本（之后对原串的追加不影响副本） |
| `str_trim(s)` | string | 去掉首尾空白 |
| `str_split(s, sep)` | strings | 按分隔符切分（`sep` 为空串时按字符切分） |
| `char_at(s, i)` | int | 第 i 个字节的字符码，越界返回 -1 |
| `chr(code)` | string | 把字符码转成 1 字节字符串 |
| `to_int(s)` | int | 解析十进制（`strtoll` 语义，非法为 0） |
| `to_str(i)` | string | 整数转十进制字符串 |
| `abs(x)` | int | 绝对值 |
| `min(a, b)` / `max(a, b)` | int | 最小/最大值 |
| `pow_i(base, exp)` | int | 整数幂（`exp < 0` 返回 0；`exp == 0` 返回 1） |
| `isqrt(n)` | int | 向下取整的平方根（负数返回 -1） |
| `gcd(a, b)` | int | 最大公约数（结果非负） |
| `time_ms()` | int | 单调时钟毫秒数（不受系统时间调整影响） |
| `rand()` | int | 伪随机数 0..32767 |
| `srand(seed)` | int | 为 `rand()` 播种（返回 0）；相同 seed 序列可复现 |
| `time()` | int | 当前 Unix 时间戳（秒） |
| `sleep_ms(ms)` | int | 睡眠毫秒 |
| `exit(code)` | — | 立即退出（低 8 位为状态码） |
| `file_read(path)` | string | 读整个文件（上限 256 MiB，超出为运行时错误；打开失败返回空串） |
| `file_write(path, data)` | int | 写文件（覆盖；成功 1，失败 0） |
| `file_append(path, data)` | int | 在文件末尾追加（不存在则创建；成功 1，失败 0） |
| `file_exists(path)` | int | 文件是否存在且可读 |
| `getenv(name)` | string | 环境变量（未设置返回空串） |
| `arg_count()` | int | 命令行参数个数（不含程序本身） |
| `arg_get(i)` | string | 第 i 个命令行参数（越界返回空串） |
| `gc()` | int | 立即触发一次垃圾回收，返回本次释放的对象数（字符串/数组自动回收，通常无需手动调用） |
| `gc_stats()` | string | GC 水位统计：`objects=… bytes=… limit=… pending=… collected=…` |
| `gc_trim()` | int | 主动把空闲堆页归还操作系统（glibc `malloc_trim` / macOS `malloc_zone_pressure_relief`），成功调用返回 1 |
| `arr_sort(a)` | int | 原地升序排序整数数组（Shell 排序），返回 0 |
| `str_sort(a)` | int | 原地按字节字典序排序 `strings` 字符串数组，返回 0 |
| `list_dir(path)` | strings | 列出目录条目名（不含 `.` 与 `..`）；打开失败返回空数组 |
| `make_dir(path)` | int | 创建目录（权限 0755），成功 1 失败 0 |
| `remove_file(path)` | int | 删除文件（`unlink`），成功 1 失败 0 |
| `remove_dir(path)` | int | 删除空目录（`rmdir`），成功 1 失败 0 |
| `cwd()` | string | 当前工作目录；失败返回空串 |

## 9. 语义细节

- 整数运算回绕（补码）。`INT64_MIN / -1` 回绕为 `INT64_MIN`，`INT64_MIN % -1` 为 0（三后端一致）。
- **运行时错误（trap）**：三个后端行为一致——把
  `cyan: runtime error: <原因> (in <函数名>, line <源码行>, pc <字节码偏移>)` 打印到 stderr 并以退出码 **70** 终止
  （行号来自 CYB v2 函数级行号表 `pc -> line`；解释器、AOT 与 JIT 的 trap/慢路径点都会给出函数名、行号与 pc）：
  - 除以零 / 取模零：`division by zero` / `modulo by zero`
  - 数组越界（读或写，含负下标）：`array index out of bounds`
  - 递归过深：`stack overflow (recursion too deep)`
  - 空指针 / 空结构体解引用：`null pointer dereference` / `null struct dereference`
  - 负长度新建数组、文件过大（> 256 MiB）等
- 递归深度上限 2000 帧（含入口 `__init__`/`main` 两帧，即用户函数最多嵌套 1998 层）。解释器帧在堆上按深度分配，
  JIT 帧直接放在原生栈上（带序言深度检查），AOT 程序按最坏帧大小自动下调上限，因此三个后端都是干净地 trap 而不会段错误。
- 字符串是共享可变缓冲区，字符串与数组由运行时 **mark/sweep GC 自动回收**：
  在 `OP_NEWARR` / 函数调用返回等安全点检查分配压力（初始阈值 8 MiB，按存活量自适应），
  也可显式调用 `gc()` 立即回收；每次回收后运行时自动调用 `malloc_trim`（glibc）或
  `malloc_zone_pressure_relief`（macOS）把空闲页归还系统，`gc_stats()` 可查看对象数/字节数/阈值/
  累计回收数，`gc_trim()` 可再次主动归还。对象地址稳定（不移动、无终结器）。解释器登记**精确根**
  （每帧只扫描前 `nlocals` 个局部槽位与前 `sp` 个求值栈槽位）；JIT（原生栈帧）与 AOT 另外
  保守扫描机器栈与 callee-saved 寄存器，因此可能把栈上残留的旧句柄晚一点回收，直到该槽被覆盖。
  `+=` 的原地追加使循环拼接为摊还 O(1)，不再 O(n²)。字符串字面量存放在常量池且**只读**：
  `string s = "ab"; s += "c";` 首次追加会复制出一个独立的可变副本，常量池中的 `"ab"` 保持不变
  （其他 `"ab"` 字面量不受影响）；两个变量共享同一个非字面量缓冲区时，对其中一个 `+=` 另一个仍可见。
- 栈式求值：函数调用参数按从左到右压栈；最多 256 个局部槽位（含编译器临时槽）。
- 表达式求值栈：解释器与 JIT 按函数的最大栈深（字节码验证器静态分析）在堆上按需分配，容量上限 65536 槽，
  远高于编译器允许的表达式嵌套上限（4096 层）。同一份表达式在解释器 / JIT / AOT 三后端都可运行或都被编译期拒绝。
- **块作用域**：`{ ... }` 与 `for` 语句引入新的词法作用域，内层可声明同名变量遮蔽外层（离开块后外层原值不变、内层变量不可见）；
  函数参数与函数体最外层同域，同一作用域内重复定义局部变量是编译错误 `redefinition of local variable`。
  重复定义全局变量同样报错 `redefinition of global variable`。
- **函数签名类型检查**：调用用户函数时逐个实参检查类型（`int` / `string` / 数组），`return` 表达式按函数返回类型检查（`int` vs `string` 不符为编译错误；`strings` 返回值可接 `strings` 或数组句柄）。
- 全局字符串数组 `string g[N];` 的元素是 `string`（与局部 `string a[N]` 行为一致）。

## 9.x 函数指针与 map

- **函数指针**：C 风格声明 `int (*fp)(int, int)`（局部、全局、参数、`static` 局部均可），
  函数名或 `&fn` 作为值赋给函数指针，`fp(a, b)` 间接调用（新指令 `OP_CALLI`）；可用 `==` 比较。
  支持返回 `int/double/string` 的函数指针与最多 16 个参数，跨 VM / JIT / AOT 三后端一致。
- **map**：内建类型 `map`（字符串键 → 64 位整数），
  `map_new()`、`map_set(m, k, v)`、`map_get(m, k)`、`map_has(m, k)`、`map_del(m, k)`、
  `map_len(m)`、`map_keys(m)`（返回字符串 `list`）、`map_clear(m)`；哈希表实现，由 GC 自动回收。

## 9.y C 兼容补充

- **`typedef`**：`typedef int myint;`、`typedef struct Point Pt;`、`typedef struct { ... } Pair;`、
  `typedef struct Point { ... } Point;`、`typedef Node *NodePtr;`；别名在类型位置（局部、全局、参数、返回值、结构体字段）直接可用。
- **前向声明与自引用结构体**：`struct Node;` 声明不完整类型；`struct Node { int val; struct Node *next; };`
  通过指针自引用；按值包含未定义结构体会在编译期报 `incomplete struct`。
- **`union`**：`union U { int i; double d; };` 所有字段共享同一槽位（偏移 0），字段读写语法同结构体，
  也支持嵌套与 `typedef union`；结构体字段可以是 union。
- **`goto` 与标签**：`label: ... goto label;`，标签函数作用域，前向/后向跳转均可；未定义标签编译期报错。
- **`char` / 整数修饰**：`char` 为 8 位字符语义（按 `int` 存储）、字符字面量 `'A'` / `'\n'` / `'\x41'`；
  `short` / `long` / `unsigned` / `signed` 修饰符被接受并归一为 64 位整数。
- **`inline`**：函数声明前可写 `inline`（语义上等价普通函数，由编译器与后端决定内联）。
- 指针字段/变量可赋值整数 `0` 作为空指针；指针与 `0` 可直接比较（`cur != 0`）。

## 9.z 可变参数与嵌套函数

- **可变参数函数（`...`）**：`int sum(int n, ...)`、`int f(...)`。调用时固定参数外加任意数量的实参，
  编译器把额外实参装进一个隐藏的 `list` 传给函数体。函数体内可用：
  - `va_list ap;`（预定义别名 `int`）+ `va_start(ap, last);` 初始化游标，`va_end(ap);` 结束；
    `va_arg(ap, int)` / `va_arg(ap, double)` / `va_arg(ap, string)` 按类型取出下一个实参（自动推进游标）。
  - 便捷形式：`va_count()`（额外实参个数）、`va_arg(i)` / `va_get(i)`（按下标取原始 64 位值）。
- **嵌套函数**：函数体内可以定义带名字的函数，定义后可在同一外层函数及其内部调用（支持递归）：
  `int add(int a, int b) { return a + b; }`。
  嵌套函数引用外层函数的局部变量时会自动做**捕获提升**（外层局部被提升为隐藏全局，在定义点初始化，
  内外层共享读写）；支持 `static`/`inline` 前缀与 typedef 返回类型。

## 9.w 多返回值与 `_Generic`

- **多返回值**：函数返回类型写成 `(int, int)` 或 `int, int`（至少两个类型），
  `return (a, b);` 返回元组（运行期是一个隐藏 `list` 句柄）；调用后可用
  `q, r = divmod(17, 5);` 或 `(q, r) = divmod(17, 5);` 解构到已有变量（也支持 `tuple t = divmod(...);` 后再 `(a, b) = t;`）。
  元组元素顺序与 `return` 列表一致，元素类型不做静态检查（按 64 位值传递，`double` 保持位模式）。
- **C11 `_Generic` 选择**：`_Generic(expr, int: e1, double: e2, string: e3, default: e4)`，
  按控制表达式的静态类型（`int`/`double`/`string`/结构体/typedef 等）只编译并求值匹配分支；
  `char` 与 `int` 视为同一类型；没有匹配且无 `default` 时编译期报错。

## 10. 编译器容量

下表是当前实现的资源容量（超出时编译期给出明确诊断，可按需调整重编）：

| 项目 | 容量 |
|---|---|
| 常量池 | 4096 个字符串 |
| 局部槽位 | 250 个（含隐藏临时槽） |
| 嵌套循环/switch | 32 层 |
| 每个 switch 的 case 数 | 128 |
| 嵌套循环的 break/continue 目标 | 每层 64 |
| 全局初始化项 | 512 |
| 源码单行长度 | 8191 字节 |
| 表达式嵌套深度（括号 / 三元 / 一元） | 4096 层（超过报 `expression nesting too deep`） |
| 宏数量 | 256 |
| `#include` 嵌套 | 16 层 |

## 11. 诊断示例

```
$ cyanc examples/hello.cy -o hello.cyb
（成功时无输出，返回 0）

$ cyanc tests/errors/type_mismatch.cy -o /tmp/x.cyb
cyanc: tests/errors/type_mismatch.cy:1: error: type mismatch in initializer of 'a': int vs string
```

## 12. 从 Aether-C / v1.0.0 迁移（破坏性变更）

v1.0.1 起把若干「静默错值」改成了确定的运行时错误（trap：stderr 打印 `cyan: runtime error: ...`，
退出码 **70**）。**旧程序（包括 Aether OS 里的 `.a` 程序）若存在以下依赖旧行为的地方，升级后会从
“算出一个错值”变成“当场终止”，移植前需要检查。**

| 场景 | v1.0.0 / Aether-C 旧行为 | v1.0.1+ 行为 | 迁移建议 |
|---|---|---|---|
| 数组越界读 `a[i]`（`i < 0` 或 `i >= arr_len(a)`） | 静默返回 `0` | trap `array index out of bounds`，退出码 70 | 访问前判断 `i >= 0 && i < arr_len(a)`，或修正下标逻辑 |
| 数组越界写 `a[i] = v` | 静默忽略 | trap `array index out of bounds`，退出码 70 | 同上；不要再用「写越界当丢弃」做边界保护 |
| 除以零 / 取模零 | 静默返回 `0` | trap `division by zero` / `modulo by zero`，退出码 70 | 先判断除数非零 |
| 递归深度 | 约 786 层后段错误（VM/JIT）、AOT 512/`st` 溢出 | 统一上限 2000 帧（含入口 2 帧），超过 trap `stack overflow (recursion too deep)` | 改写为迭代或显式栈；不要依赖旧的“更深会崩溃” |
| `const` 变量赋值 / 复合赋值 / `++` `--` | 被忽略，照常修改 | 编译错误 `cannot assign/modify const variable` | 去掉 `const` 或删除赋值 |
| `string` 赋值后 `+=` | 重新赋值新串的指针，`b` 不变 | 共享可变缓冲区：`a = b; a += "x"`（`b` 不是字面量时）会同时改 `b` | 需要独立副本时用 `str_copy(b)` |
| 字符串字面量被 `+=` 改写（v1.3.0 修复） | `string s = "K"; s += "x"` 会改写常量池中的 `"K"`，之后所有 `"K"` 都变成 `"Kx"` | 字面量只读：首次 `+=` 自动复制为独立可变副本，常量池不变 | 无需迁移；依赖字面量被改写副作用的代码需改用普通变量 |
| `s[i]`（`s` 为 `string` 标量）| 被当作整数数组读取句柄邻内存（乱码） | 编译期错误 `cannot index string variable ... (use char_at)` | 用 `char_at(s, i)` |
| 字符串字面量超长 / 含 `\0` / 未知转义（v1.3.0 修复） | 静默截断到 255 字节 / 1 字节，`\x41` 退化为 `x41` | 编译期错误（`too long` / `NUL byte in string literal` / `unknown escape sequence`）；`\xHH` 正确解码 | 拆分长字面量；用 `chr(0)` 或 `"..." + chr(0) + "..."` 构造含 NUL 串；改写转义 |
| `read_line()` 到 EOF | 一直返回空串，无法区分 EOF 与空行 | 仍返回空串，但新增 `eof()` 可在读到 EOF 后区分 | 循环改为 `while (!eof()) { s = read_line(); ... }` |
| `file_read` 读取超大文件 | 静默截断/失败 | 超过 256 MiB trap `file too large (limit 256 MiB)` | 分块读取 |

非破坏性说明：

- 表达式嵌套上限为 4096 层（超过会在编译期报 `expression nesting too deep`，不再触发编译器段错误）；
  解释器 / JIT / AOT 使用同一上限，不再出现「AOT 能算、VM 报 invalid bytecode」。
- 除零、越界等 trap 在解释器 / JIT / AOT 三后端输出相同错误信息与退出码，便于脚本统一判断 `$? = 70`。
- `INT64_MIN / -1` 与 `INT64_MIN % -1` 统一回绕为 `INT64_MIN` / `0`，不再产生 SIGFPE。

