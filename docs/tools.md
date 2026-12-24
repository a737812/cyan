# 开发工具说明

除编译器/运行时外，仓库提供以下命令行工具（`make` 后位于 `build/`，`make install` 一起安装）：

## cyanfmt（格式化）

```sh
cyanfmt prog.cy            # 输出格式化后的源码到 stdout
cyanfmt -i prog.cy         # 原地格式化
cyanfmt --check prog.cy    # 检查是否已格式化（未格式化退出码 1）
```

规则：4 空格缩进按花括号层级；`#` 预处理行保持原样；去除行尾空白与多余空行；字符串与注释内容不被改写。

## cyanlint（静态检查）

```sh
cyanlint prog.cy           # 编译器诊断 + 风格检查（tab、行尾空白、超长行）
cyanlint --strict prog.cy  # 任何警告都使退出码为 1
cyanlint --json prog.cy    # 机器可读输出
```

## cyanrepl（交互式 REPL）

```sh
cyanrepl
cyan> int x = 5;
ok
cyan> x * 2
10
cyan> :vars
int x = 5;
```

声明与函数保留在会话顶层，语句追加到 `main()`；不带分号的行按表达式求值并打印。命令：`:help :reset :vars :quit`。

## cyanlsp（语言服务器）

`cyanlsp` 在 stdin/stdout 上提供 JSON-RPC LSP 服务：

- `initialize` → capabilities：`textDocumentSync: 1`、`completionProvider`、`hoverProvider`
- `textDocument/didOpen` / `didChange` → `publishDiagnostics`（来自 `cyanc --check`）
- `textDocument/completion` → 关键字与内建函数补全
- `textDocument/hover` → 关键字/内建函数说明
- `shutdown` / `exit`

## VSCode 扩展

`editors/vscode/` 提供 `package.json`、`language-configuration.json`、`syntaxes/cyan.tmLanguage.json`，
注册 `.cy` 文件类型与 TextMate 语法高亮。
