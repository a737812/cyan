# Cyan 字节码规范（CYB v14）

Cyan 程序以 `.cyb` 文件分发，由 `cyanvm`（解释器 / JIT）执行，或由 `cyanaot` 翻译为原生可执行文件。
本文档描述文件格式、指令集与运行时 ABI —— 它们共同构成 `1.0` 版的稳定接口。

## 1. 类型模型

运行时所有值统一为 64 位有符号整数：

- `int`：整数
- `string`：指向运行时 `CStr` 对象的句柄（`{len, cap, char *data}`，数据以 NUL 结尾）。字符串是共享、可变的；
  常量池中的原始字节在程序启动时由运行时包装成 `CStr` 句柄（`rt_str_from_literal`），`pushs` 压入的是句柄
- `array`：`int64*` 指针，元素前面一个槽位存长度（`arr[-1] == len`），元素为 `int64`
- `strings`：字符串数组，即元素为字符串指针的 `array`
- 类型由编译器静态跟踪，运行时不做动态类型检查

## 2. 文件格式

全部小端：

```
偏移  大小  内容
0     4     魔数 "CYAN"
4     2     版本 = 14
6     2     标志 = 0
8     4     常量池数 nconst
12    4     函数数 nfunc
16    4     全局变量数 nglob
20    4     入口函数索引 entry（编译器生成的 __init__）
24    ...   常量池：nconst 个 [u32 len][bytes]
...   ...   函数表：nfunc 个：
               [u32 name_len][name]
               [u16 nlocals][u16 nparams]
               [u32 code_len][code...]
               [u32 nlines][u32 pc][u32 line] × nlines   （v2 行号表：pc 升序）
```

加载器（`bytecode.c`）的校验：文件 ≥ 24 字节、魔数为 `CYAN`、版本为 14、`nconst/nfunc ≤ 100000`、
`nglob ≤ 1000000`、`code_len ≤ 16 MiB`、`nlines ≤ code_len + 1`、entry 在范围内；任何越界都返回错误而不是崩溃。
`cyanas` 生成的字节码行号表为空（`nlines = 0`）。运行时 trap 用行号表把当前 `pc` 映射为源码行号。

## 3. 指令集

每条指令 1 字节操作码，后跟小端操作数。`rel32` 为相对**下一条指令**的有符号偏移。
栈上限 65536 槽（`CYAN_STACK_CAP`）：VM 每帧的求值栈按需增长到该上限；JIT 的验证器静态计算函数所需最大栈深并据此分配，
需要超过上限的手写字节码会回退到解释器；`cyanc` 的表达式嵌套上限（4096 层）保证其产物远低于这一上限。

| 码 | 助记符 | 操作数 | 语义 |
|---|---|---|---|
| 0x00 | `nop` | | — |
| 0x01 | `push i32` | i32 | 压入常量（符号扩展为 64 位） |
| 0x02 | `pushs idx` | u32 | 压入常量池字符串句柄 |
| 0x03 | `load slot` | u16 | 压入局部变量 |
| 0x04 | `store slot` | u16 | 弹出到局部变量 |
| 0x05 | `gload idx` | u32 | 压入全局变量 |
| 0x06 | `gstore idx` | u32 | 弹出到全局变量 |
| 0x07 | `pop` | | 丢弃栈顶 |
| 0x08 | `dup` | | 复制栈顶 |
| 0x10 | `add` | | b=pop, a=pop, push(a+b)（回绕） |
| 0x11 | `sub` | | a-b（回绕） |
| 0x12 | `mul` | | a*b（回绕） |
| 0x13 | `div` | | a/b（向零取整；除零 trap；`INT64_MIN/-1` 回绕为 `INT64_MIN`） |
| 0x14 | `mod` | | a%b（除零 trap；`INT64_MIN%-1` 为 0） |
| 0x15 | `neg` | | -a（回绕） |
| 0x16 | `band` | | a&b |
| 0x17 | `bor` | | a\|b |
| 0x18 | `bnot` | | ~a |
| 0x19 | `bxor` | | a^b |
| 0x1a | `shl` | | a<<(b&63) |
| 0x1b | `shr` | | a>>(b&63)（算术右移） |
| 0x20 | `eq` | | a==b |
| 0x21 | `ne` | | a!=b |
| 0x22 | `lt` | | a<b |
| 0x23 | `le` | | a<=b |
| 0x24 | `gt` | | a>b |
| 0x25 | `ge` | | a>=b |
| 0x26 | `lnot` | | !a（0→1，非 0→0） |
| 0x28 | `jmp rel32` | i32 | 跳转 |
| 0x29 | `jz rel32` | i32 | 弹出；为 0 则跳转 |
| 0x2a | `jnz rel32` | i32 | 弹出；非 0 则跳转 |
| 0x30 | `call fidx` | u32 | 调用函数：参数按顺序自栈底向栈顶，弹出参数并压入返回值 |
| 0x31 | `calln nidx` | u32 | 调用原生函数（见 §4）：弹出 `cyanrt_argc[nidx]` 个参数并压入返回值 |
| 0x33 | `calli argc` | u32 | 间接调用：栈上依次为 `argc` 个实参和函数索引（栈顶）；弹出函数索引后调用 `fi` 并压入返回值 |
| 0x32 | `ret` | | 弹出栈顶作为返回值并返回（栈空返回 0） |
| 0x40 | `newarr` | | pop 长度 n → push 新数组（元素清零） |
| 0x41 | `aload` | | pop 下标 i, pop 数组 a → push a[i]（越界 trap） |
| 0x42 | `astore` | | pop 值 v, pop 下标 i, pop 数组 a → a[i]=v（越界 trap） |
| 0x43 | `alen` | | pop 数组 a → push 长度 |
| 0x44 | `newobj nfields` | | pop 字段数 n → push 零初始化结构体句柄（布局同数组，长度在 `[-1]`）（v3） |
| 0x45 | `fget idx` | u16 | pop 句柄 → push 字段 idx（v3） |
| 0x46 | `fset idx` | u16 | pop 值、pop 句柄 → 写字段 idx（v3） |
| 0x47 | `addr_local slot` | u16 | push 局部槽位地址（v3） |
| 0x48 | `addr_glob idx` | u32 | push 全局槽位地址（v3） |
| 0x49 | `pload` | | pop 地址 → push `*(i64*)addr`（空指针 trap）（v3） |
| 0x4a | `pstore` | | pop 值、pop 地址 → `*(i64*)addr = v`（空指针 trap）（v3） |
| 0x50 | `halt` | | 结束程序（返回 0） |

比较指令把布尔结果规范化为 0/1。整数运算回绕；除零、取模零、数组越界、递归溢出都是 **runtime trap**：
向 stderr 输出 `cyan: runtime error: <msg>` 并以退出码 70 结束（解释器 / JIT / AOT 完全一致）。

### 汇编语法（`cyanas`）

```
; 注释
.globals 2
.func main 2 0
  push 42
  load 0
  add
  calln 1        ; print_int
  push 0
  ret
.end
```

`.func <name> <nlocals> <nparams>` 开始一个函数，`.end` 结束；标签写成 `name:`，跳转指令接受标签名。
汇编文件以 `.cya` 为后缀，输出与 `cyanc` 相同的 `.cyb` 格式。

## 4. 原生函数表

原生函数编号是 ABI 的一部分（`include/cyanrt.h`）：

| 编号 | 名称 | 参数个数 | 返回值 |
|---|---|---|---|
| 0 | `PRINT`（保留） | 1 | 0 |
| 1 | `print_int` | 1 | int |
| 2 | `print_str` | 1 | int |
| 3 | `puts` | 1 | int |
| 4 | `read_line` | 0 | string |
| 5 | `str_len` | 1 | int |
| 6 | `str_concat` | 2 | string |
| 7 | `str_eq` | 2 | int |
| 8 | `str_cmp` | 2 | int |
| 9 | `str_sub` | 3 | string |
| 10 | `str_find` | 2 | int |
| 11 | `str_upper` | 1 | string |
| 12 | `str_lower` | 1 | string |
| 13 | `str_replace` | 3 | string |
| 14 | `str_trim` | 1 | string |
| 15 | `str_split` | 2 | strings |
| 16 | `char_at` | 2 | int |
| 17 | `chr` | 1 | string |
| 18 | `to_int` | 1 | int |
| 19 | `to_str` | 1 | string |
| 20 | `abs` | 1 | int |
| 21 | `min` | 2 | int |
| 22 | `max` | 2 | int |
| 23 | `pow_i` | 2 | int |
| 24 | `isqrt` | 1 | int |
| 25 | `gcd` | 2 | int |
| 26 | `time_ms` | 0 | int |
| 27 | `rand` | 0 | int |
| 28 | `sleep_ms` | 1 | int |
| 29 | `exit` | 1 | 不返回 |
| 30 | `file_read` | 1 | string |
| 31 | `file_write` | 2 | int |
| 32 | `getenv` | 1 | string |
| 33 | `arg_count` | 0 | int |
| 34 | `arg_get` | 1 | string |
| 35 | `str_append` | 2 | string（原地追加，返回第一个参数） |
| 36 | `str_copy` | 1 | string |
| 37 | `eof` | 0 | int |
| 38 | `file_exists` | 1 | int |
| 39 | `gc` | 0 | int（立即回收，返回释放对象数） |
| 40 | `srand` | 1 | int（为 `rand` 播种，返回 0） |
| 41 | `time` | 0 | int（Unix 时间戳，秒） |
| 42 | `arr_sort` | 1 | int（原地升序排序整数数组） |
| 43 | `str_sort` | 1 | int（原地按字典序排序字符串数组） |
| 44 | `list_dir` | 1 | strings（目录条目名，不含 `.` `..`） |
| 45 | `make_dir` | 1 | int（创建目录，成功 1） |
| 46 | `remove_file` | 1 | int（删除文件，成功 1） |
| 47 | `cwd` | 0 | string（当前工作目录） |
| 48 | `remove_dir` | 1 | int（删除空目录，成功 1） |
| 49 | `file_append` | 2 | int（文件末尾追加，成功 1） |
| 50 | `fadd` | 2 | double（IEEE-754 double 加法，参数/结果为位模式） |
| 51 | `fsub` | 2 | double |
| 52 | `fmul` | 2 | double |
| 53 | `fdiv` | 2 | double（按 IEEE 语义，除零得 inf/NaN，不 trap） |
| 54 | `fneg` | 1 | double |
| 55 | `flt` / 56 | `fle` / 57 `fgt` / 58 `fge` | 2 | int（0/1） |
| 59 | `feq` | 2 | int（0/1） |
| 60 | `fne` | 2 | int（0/1） |
| 61 | `print_double` | 1 | int（`%.15g` 打印并换行） |
| 62 | `to_double` | 1 | double（int → double） |
| 63 | `double_to_int` | 1 | int（向零截断） |
| 64 | `list_new` | 0 | list |
| 65 | `list_push` | 2 | int（新长度） |
| 66 | `list_pop` | 1 | 元素槽（空表 trap） |
| 67 | `list_get` | 2 | 元素槽（越界 trap） |
| 68 | `list_set` | 3 | 0 |
| 69 | `list_len` | 1 | int |
| 70 | `list_insert` | 3 | int（新长度） |
| 71 | `list_remove` | 2 | 被删除元素槽 |
| 72 | `list_clear` / 73 `list_reverse` / 74 `list_sort` | 1 | 0 |
| 75 | `list_contains` | 2 | int（0/1） |
| 76 | `list_get_str` | 2 | string（同 list_get，类型标注为 string） |
| 77 | `list_join` | 2 | string |
| 78 | `list_clone` | 1 | list |
| 79 | `err_get` | 0 | int（0/1：是否有 pending error） |
| 80 | `err_msg` | 0 | string |
| 81 | `err_clear` | 0 | 0 |
| 82 | `throw` | 1 | 0（设置 pending error） |
| 83 | `obj_copy` | 1 | struct（分配新对象并复制所有字段槽，编译器用于结构体初始化/赋值） |
| 84 | `ffi_open` | 1 | int（dlopen 句柄，0=失败并置 error） |
| 85 | `ffi_sym` | 2 | int（dlsym 地址，0=失败并置 error） |
| 86 | `ffi_call` | 7 | int（fn, a0..a5 六个整数/指针参数） |
| 87 | `ffi_to_cstr` | 1 | int（malloc 的 char*） |
| 88 | `ffi_from_cstr` | 1 | string |
| 89 | `ffi_free` | 1 | 0 |
| 90 | `ffi_call_i32` | 7 | int（函数返回 32 位 int，符号扩展） |
| 91 | `gui_open` | 3 | int（1 成功 / 0 无显示或未打开） |
| 92 | `gui_close` | 0 | 0 |
| 93 | `gui_poll` | 0 | int（1=窗口被关闭） |
| 94 | `gui_clear` | 1 | 0 |
| 95 | `gui_rect` | 5 | 0 |
| 96 | `gui_text` | 4 | 0 |
| 97 | `gui_flush` | 0 | 0 |
| 98 | `gui_alert` | 2 | int（1/0） |
| 99 | `err_die` | 0 | 0（若仍有 pending error：向 stderr 打印 `cyan: uncaught error: …` 并 `exit(1)`；编译器在 `__init__` 调用 `main` 后发射） |
| 100 | `format` | 2 | string（fmt, tag/value list；printf 风格：标志/宽度/精度/`*`，%d %i %u %x %X %o %c %s %f %e %g %p %%） |
| 101 | `str_set` | 3 | string（写入 s[i] 后返回可能已复制的新句柄） |
| 102 | `ffi_invoke` | 3 | int/double bits（fn, args list, want_double；混合 GP/FP 参数 + 可变参数） |
| 103 | `map_new` | 0 | map 句柄（字符串键 → i64 值的哈希表，GC 管理） |
| 104 | `map_set` | 3 | 1（map, key, val） |
| 105 | `map_get` | 2 | val（不存在返回 0；map, key） |
| 106 | `map_has` | 2 | 1 / 0 |
| 107 | `map_del` | 2 | 1（删除成功）/ 0 |
| 108 | `map_len` | 1 | int |
| 109 | `map_keys` | 1 | list（字符串句柄） |
| 110 | `map_clear` | 1 | 0 |
| 111 | `gui_pixel` | 3 | 0 |
| 112 | `gui_rect_line` | 5 | 0 |
| 113 | `gui_line` | 5 | 0 |
| 114 | `gui_circle` | 4 | 0（填充圆） |
| 115 | `gui_circle_line` | 4 | 0 |
| 116 | `gui_triangle` | 7 | 0 |
| 117 | `gui_text_ex` | 5 | 0（字号倍率 1–32） |
| 118 | `gui_text_width` | 2 | int（字节宽度估算 `len * 6 * size`） |
| 119 | `gui_width` / 120 `gui_height` | 0 | int（客户区尺寸） |
| 121 | `gui_set_title` | 1 | 0 |
| 122 | `gui_set_size` | 2 | 0 |
| 123 | `gui_mouse_x` / 124 `gui_mouse_y` | 0 | int |
| 125 | `gui_mouse_down` | 1 | int（1 左键 / 2 中键 / 3 右键） |
| 126 | `gui_mouse_pressed` | 1 | int（本帧按下） |
| 127 | `gui_mouse_released` | 1 | int（本帧释放） |
| 128 | `gui_mouse_wheel` | 0 | int（本帧滚轮增量） |
| 129 | `gui_key` | 0 | int（本帧最后输入字符） |
| 130 | `gui_key_pressed` | 1 | int（本帧按下） |
| 131 | `gui_key_down` | 1 | int（当前按住） |
| 132 | `gui_clipboard_set` | 1 | int（1/0） |
| 133 | `gui_clipboard_get` | 0 | string |
| 134 | `gui_button` | 5 | int（本帧点击返回 1） |
| 135 | `gui_checkbox` | 4 | int（新勾选状态） |
| 136 | `gui_slider` | 5 | int（新值） |
| 137 | `gui_input` | 5 | string（编辑后的文本） |
| 138 | `gui_fullscreen` | 1 | 0 |
| 139 | `gui_ellipse` | 5 | 0（填充椭圆） |
| 140 | `gui_ellipse_line` | 5 | 0 |
| 141 | `gui_text_height` | 1 | int（`12 * size`） |
| 142 | `gc_stats` | 0 | string（`objects=… bytes=… limit=… pending=… collected=…`） |
| 143 | `gc_trim` | 0 | int（归还空闲堆页，成功 1） |
| 144 | `gui_resized` | 0 | int（本帧尺寸变化 1） |
| 145 | `gui_focused` | 0 | int（当前有键盘焦点 1） |
| 146 | `gui_focus_gained` | 0 | int（本帧获得焦点 1） |
| 147 | `gui_focus_lost` | 0 | int（本帧失去焦点 1） |

参数个数由 `cyanrt_argc[148]`（`NAT_COUNT`）给出，解释器、JIT 与 AOT 读取同一张表。
调用约定：参数在栈上按从左到右排列（最左参数在栈较低处），返回值由运行时压栈。

## 5. 函数调用约定

- 局部槽位：参数占据 `0..nparams-1`，其余局部变量从 `nparams` 开始编号，由编译器静态分配。
- 调用：`call fidx` 从当前栈顶依次弹出 `nparams` 个值传入被调函数的新帧。
- 返回值：`ret` 弹出栈顶返回给调用者；调用者将返回值压栈。
- 递归深度上限 2000 帧；超限时 trap（退出码 70），不会段错误：
  - 解释器与 JIT 的帧（`locals[256] + st[1024]`，10 KiB）按深度放在预分配的堆池里；
  - AOT 在编译期做栈深度数据流分析：每个函数的操作数栈数组按精确最大深度分配（不再固定 512），
    并为每个函数生成递归计数包装器；若最坏帧过大，上限会自动下调以适配 C 栈。
- JIT（`cyanjit_x64.c` / `cyanjit_arm64.c`）在进程内把字节码翻译为机器码；无法编译的函数回退解释器；
  设置 `CYAN_JIT=0` 可强制纯解释执行。
- AOT（`cyanaot`）常用选项：`-g`（在生成的 C 里插入 `#line` 并给 C 编译器加 `-g`，ELF 带源码行调试信息）、
  `--target <triple>`（使用 `<triple>-gcc` 交叉编译，如 `aarch64-linux-gnu`）、
  `--lib [--export a,b] [--header out.h]`（生成共享库 `.so` 与 C 头文件，导出 `cyan_<name>(int64_t …)` 包装函数）、
  `--emit-c`（C 写到 `<out>.c` 且仍编译二进制）、`--c-file <path>`（C 另存并继续编译）、`--c-only`（只输出 C）、`--keep-c`。
- AOT（`cyanaot`）把每个函数翻译成一个 C 函数（`fnbody_<i>(i64 p0, …)` + 保持 `const i64 *` 签名的包装 `fn_<i>`），默认用 `-O3` 编译；
  操作数栈按逐 pc 的抽象深度分析结果映射为静态 C 槽位 `S[0..smax-1]`（常量下标，编译器可整体寄存器化），不再有动态 `sp` 索引
  （`CYAN_AOT_OPT` 可覆盖，支持空格分隔的多个开关如 `CYAN_AOT_OPT="-O3 -flto"`），附带内嵌的运行时源码编译成本机 ELF；
  浮点算术/比较/转换（`FADD … DOUBLE_TO_INT`）直接生成 C `double` 表达式内联，不经 `cyanrt_native`；生成的程序先把常量池包装成字符串句柄，
  再 `cyanrt_init(argc-1, argv+1)` 并调用入口函数。AOT 的 `st[]` 分析失败会报错而不是生成不安全代码。

## 6. 版本与兼容性

- 魔数 `CYAN` + 版本 14 的文件由 2.12 及之后所有工具互认（v2 增加行号表，v3 增加结构体/指针指令，v12 增加间接调用 `calli`，v13 扩展 GUI 原生函数表，v14 增加 GC 水位/归还与 GUI resize/focus 查询；原生辅助表扩到 148 项：50–63 浮点 / 64–78 list / 79–82 错误 / 83 struct 复制 / 84–90 FFI / 91–98 GUI 基础 / 99 err_die / 100 format / 101 str_set / 102 ffi_invoke / 103–110 map / 111–141 GUI 绘制·事件·剪贴板·控件 / 142–143 GC 统计与归还 / 144–147 GUI resize/focus）；
  旧版本文件会被以 `unsupported version N` 拒绝。
- 新增指令或改变原生函数编号需要提升版本号。
- 前身 AetherRT 的 `AEBC` 字节码与本规范不兼容（加载器会明确拒绝）。
