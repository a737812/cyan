# cypm — Cyan 包管理器

`cypm` 是配套的包管理与构建工具（`tools/cypm.py`，`make` 会把它复制到 `build/cypm`，
`make install` 安装到 `/usr/local/bin`；需要 python3）。

## 概念

- **清单**：项目根目录的 `cyan.json`
  ```json
  { "name": "demo", "version": "0.1.0", "dependencies": { "mathx": "file:../mathx-1.0.0.cypkg" } }
  ```
- **包**：任何含 `cyan.json` + `src/` 的目录，经 `cypm pack` 打成
  `dist/<name>-<version>.cypkg`（tar.gz，含 `cyan.json`、`src/`、可选的 `README.md`/`LICENSE`）。
- **安装位置**：`./vendor/<name>/`（解包后的包目录）；编译器通过 `-I vendor/<name>/src` 找到包内头文件。
- **包的入口文件**：`src/<name>.cy`（或在包内 `src/` 里放多个 `.cy`，用户按需 `#include <文件.cy>`）。
- 标准库 `lib/std` 由 cypm 自动加到 `-I`，无需声明依赖。

## 命令

| 命令 | 作用 |
|---|---|
| `cypm init [name]` | 在当前目录创建 `cyan.json` 与 `src/main.cy` 模板 |
| `cypm pack` | 把当前目录打包成 `dist/<name>-<version>.cypkg` |
| `cypm add <file.cypkg \| 包目录>` | 解包到 `vendor/<name>/` 并写入 `cyan.json` 的 `dependencies`（`file:` 相对路径） |
| `cypm remove <name>` | 删除依赖与 `vendor/<name>/` |
| `cypm install` | 按 `cyan.json` 重新安装/校验所有依赖 |
| `cypm list` | 列出依赖、已装版本、是否已安装、来源 |
| `cypm build [--out FILE]` | `cyanc src/main.cy -I lib/std -I vendor/*/src -o build/<name>.cyb` |
| `cypm run [args...]` | 构建后用 `cyanvm` 运行（可加参数） |

环境变量：`CYAN_BIN`（cyanc/cyanvm 所在目录，默认查找 `./build` 与脚本所在目录）、
`CYAN_STD`（标准库目录，默认仓库 `lib/std`）、`CYAN_RUNNER`（如在 CI 上跑 ARM64 时设
`qemu-aarch64 -L /usr/aarch64-linux-gnu`）。

## 端到端示例

```bash
# 1) 写一个库包
mkdir -p mathx/src && cd mathx
echo '{"name":"mathx","version":"1.0.0"}' > cyan.json
cat > src/mathx.cy <<'CY'
namespace mathx {
    int triple(int x) { return x * 3; }
}
CY
cypm pack                      # -> dist/mathx-1.0.0.cypkg

# 2) 应用引用它
mkdir -p ../demo/src && cd ../demo
cypm init demo
cat > src/main.cy <<'CY'
#include <std.cy>
#include <mathx.cy>
int main() {
    print(mathx::triple(14));       // 42
    print(std_math::factorial(5));  // 120
    return 0;
}
CY
cypm add ../mathx/dist/mathx-1.0.0.cypkg
cypm list
cypm run
```

## 说明与当前限制

- 依赖来源仅支持本地 `file:`（`.cypkg` 或包目录）；没有在线注册表/版本求解（后续可扩展）。
- 所有依赖平铺安装，不处理传递依赖/版本冲突；`cypm install` 对 `file:` 依赖总是重新解包。
- 包内代码通过 `#include <文件.cy>` 引入，命名冲突用 `namespace` 避免（见 `docs/language.md` §7.1）。
