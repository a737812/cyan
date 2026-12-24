# cypm — Cyan 包管理器

`cypm` 是配套的包管理与构建工具（`tools/cypm.py`，`make` 产出 `build/cypm`，`make install` 安装；需要 python3）。

## 概念

- **清单**：项目根目录的 `cyan.json`
  ```json
  { "name": "demo", "version": "0.1.0", "dependencies": { "mathx": "^1.0.0" } }
  ```
  依赖值是 **版本约束**（`^1.0.0`、`~1.2.0`、`>=1.0.0 <2.0.0`、`1.2.3`、`*`）或本地来源（`file:../x.cypkg`、`file:../pkg-dir`）。
- **在线注册表**：一个 HTTP(S) JSON 索引（默认 `https://api.github.com/repos/a737812/cyan-packages/contents/index.json`，
  可用 `CYPM_REGISTRY` 环境变量或 `cyan.json` 的 `registry` 字段覆盖）：
  ```json
  {"packages": {"mathx": {"versions": {
      "1.1.0": {"url": ".../mathx-1.1.0.cypkg", "deps": {"strutil": "^1.0.0"}},
      "2.0.0": {"url": ".../mathx-2.0.0.cypkg", "deps": {}}}}}}
  ```
- **包**：任何含 `cyan.json` + `src/` 的目录，经 `cypm pack` 打成 `dist/<name>-<version>.cypkg`（tar.gz）。
- **解析**：`cypm add mathx@^1.0.0` / `cypm install` 会拉取注册表，做 **semver 回溯求解**
  （满足所有直接与传递约束的最高版本；传递依赖从每个包自己的 `cyan.json` 读取；冲突时回溯换版本），
  下载 `.cypkg` 解包到 `vendor/<name>/`，并把结果写入 `vendor/lock.json`。
- **消费**：所有已安装包（含传递依赖）与 `lib/std` 都会作为 `-I` 传给编译器，包内 `#include <other.cy>` 可直接解析。
- **发布索引**：`cypm index <dir>` 扫描目录里所有 `.cypkg`，生成 `index.json`（url 为相对路径；发布时改成可下载 URL）。

## 命令

| 命令 | 作用 |
|---|---|
| `cypm init [name]` | 创建 `cyan.json` 与 `src/main.cy` 模板 |
| `cypm pack` | 打包当前目录为 `dist/<name>-<version>.cypkg` |
| `cypm add <name[@constraint]>` | 从注册表解析并安装（含传递依赖），写回 `cyan.json` |
| `cypm add <file.cypkg \| dir>` | 从本地包安装并记录 `file:` 依赖 |
| `cypm remove <name>` | 删除依赖并重新求解、清理不再需要的传递包 |
| `cypm install` | 按 `cyan.json` 完整解析 + 安装（写 `vendor/lock.json`） |
| `cypm list` | 列出直接依赖（版本/是否安装/约束）与它们声明的传递依赖 |
| `cypm search [term]` | 搜索注册表索引 |
| `cypm build [--out FILE]` | `cyanc src/main.cy -I lib/std -I vendor/*/src -o build/<name>.cyb` |
| `cypm run [args...]` | 构建后用 `cyanvm` 运行 |
| `cypm index <dir>` | 生成注册表索引 `index.json` |

环境变量：`CYAN_BIN`、`CYAN_STD`、`CYAN_RUNNER`（如 `qemu-aarch64 -L …`）、`CYPM_REGISTRY`。

## 端到端示例（使用在线注册表）

```bash
mkdir -p demo/src && cd demo
cypm init demo
cat > src/main.cy <<'CY'
#include <mathx.cy>
int main() {
    print(mathx::triple(7));        // 21
    print(mathx::label(5));         // [15]  （mathx 1.1.0 依赖 strutil ^1.0.0，自动安装）
    return 0;
}
CY
cypm add "mathx@^1.0.0"      # 解析 → mathx 1.1.0 + strutil 1.2.0
cypm list
cypm run
```

`cyan-packages` 注册表仓库包含 `strutil`（1.0.0 / 1.2.0）、`mathx`（1.0.0 / 1.1.0 依赖 `strutil ^1.0.0` / 2.0.0），
`cypm add "mathx@^1.0.0"` 选 1.1.0，`"mathx@^2.0.0"` 选 2.0.0，`"mathx@>=1.0.0 <2.0.0"` 选 1.1.0。

## 说明

- 依赖必须建在各自的 `cyan.json` 里并在源码中 `#include <被依赖包的文件.cy>`（与 C 头文件类似）。
- 包内代码用 `namespace` 隔离名字（见 `docs/language.md` §7.1）。
- 注册表索引的 `url` 指向 `.cypkg` 的直链（默认注册表使用 GitHub contents API 的 raw 形式，无需额外工具）。
