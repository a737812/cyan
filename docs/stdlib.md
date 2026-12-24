# Cyan 标准库（`lib/std/`）

标准库用 Cyan 自身编写，按命名空间分层，放在仓库 `lib/std/` 下。用法：

```c
#include <std.cy>        // 一次引入全部模块（internal 各自 include-once）
// 或者按需： #include <str.cy>
int main() {
    print(std_str::starts_with("hello", "he"));
    print(std_math::factorial(5));
    return 0;
}
```

编译时给编译器 `-I lib/std`（`cypm build` 会自动加上；`tests/run_tests.sh` 也已加）。
内建函数（如 `gcd`、`abs`、`min`、`str_len`）是全局的，不能用命名空间限定。

| 文件 | 命名空间 | 内容 |
|---|---|---|
| `str.cy` | `std_str` | `starts_with(s, pre)` `ends_with(s, suf)` `contains(s, sub)` `repeat(s, n)` `reverse(s)` `pad_left(s, w, pad)` `pad_right(s, w, pad)` `words(s)`（按空白切词 → `strings`）`join(parts, sep)` `split_lines(s)` `strip_prefix(s, pre)` `strip_suffix(s, suf)` `is_space(c)` |
| `math.cy` | `std_math` | `clamp(x, lo, hi)` `min3(a,b,c)` `max3(a,b,c)` `sign(x)` `avg(a,b)` `abs_diff(a,b)` `lcm(a,b)` `is_prime(n)` `factorial(n)` `sum_range(lo, hi)` |
| `list.cy` | `std_list` | `sum(xs)` `product(xs)` `max_val(xs)` `min_val(xs)` `index_of(xs, v)` `range(start, end, step)` `filled(n, v)` `concat(a, b)` `slice(xs, from, to)` `join_ints(xs, sep)` |
| `io.cy` | `std_io` | `read_lines(path)`（→ `strings`，读失败时 `err_get()` 为 1）`write_lines(path, lines)` `read_ints(path)`（→ `list`） |
| `os.cy` | `std_os` | `env(name)` `basename(path)` `dirname(path)` `ext(path)` `join_path(a, b)`（+ 内部 `last_index(s, sub)`） |
| `std.cy` | — | 伞文件：include 以上全部 |

常用组合示例：

```c
#include <std.cy>
int main() {
    strings ws = std_str::words("  alpha   beta gamma ");
    print(std_str::join(ws, ", "));            // alpha, beta, gamma
    list xs = std_list::range(1, 6, 1);        // 1..5
    print(std_list::sum(xs));                  // 15
    print(std_list::join_ints(xs, "-"));       // 1-2-3-4-5
    print(std_os::ext("/tmp/notes.txt"));      // txt
    return 0;
}
```
