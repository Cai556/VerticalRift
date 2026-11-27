# 把本项目上传到 GitHub

仓库**已经推送到 <https://github.com/Cai556/VerticalRift>**（分支 `main`，98 个文件，约 18MB）。
下面这份流程留作以后换机器 / 重建仓库时的参考。

---

## 方式一：命令行（推荐，3 条命令）

### 第 1 步：在 GitHub 建空仓库

1. 打开 <https://github.com/new>
2. **Repository name** 填 `VerticalRift`（想叫别的也行）
3. 选 Public / Private（作业建议 Private，答辩后再改公开）
4. **不要**勾选 "Add a README file" / ".gitignore" / "license"
   —— 本地已经有了，勾了会冲突
5. 点 **Create repository**，页面会显示一串地址，形如：
   `https://github.com/你的用户名/VerticalRift.git`

### 第 2 步：把地址加到本地仓库并推送

在项目文件夹里打开 **Git Bash**（或 PowerShell），执行：

```bash
cd "<项目路径>"

git remote add origin https://github.com/你的用户名/VerticalRift.git
git branch -M main
git push -u origin main
```

第一次推送会弹出 **Git Credential Manager** 的登录窗口：
选 "Sign in with your browser" → 浏览器里点授权即可，之后不用再输密码。

> 如果提示 `remote origin already exists`，说明之前加过，改成：
> `git remote set-url origin https://github.com/你的用户名/VerticalRift.git`

### 第 3 步：确认

刷新 GitHub 页面，能看到 README、`src/`、`web/`、`VerticalRift.cpp`、`docs/` 就成功了。

---

## 方式二：GitHub Desktop（不想碰命令行）

1. 下载安装 <https://desktop.github.com/>
2. 登录你的 GitHub 账号
3. 菜单 **File → Add Local Repository** → 选 `<项目路径>`
4. 右上角点 **Publish repository**，填名字 `VerticalRift`，选是否 Private，点发布

---

## 提交作者

仓库里的提交作者已固定为本账号的 noreply 邮箱：

```
Cai556 <306214047+Cai556@users.noreply.github.com>
```

这样 GitHub 上只会显示一个贡献者，也不会把邮箱暴露在提交记录里。
换机器后先确认一次身份：

```bash
cd "<项目路径>"
git config user.name  "Cai556"
git config user.email "306214047+Cai556@users.noreply.github.com"
```

> 不要用 `noreply@example.com` 之类的占位邮箱：那样提交不会挂到你账号下，
> 贡献者里会多出一个"陌生人"。要改邮箱只能 `git commit --amend --reset-author`
> 改最新一笔；已经推上去的历史得 `git rebase --root` 或重建仓库。

---

## 以后改了代码怎么更新

```bash
git status                 # 看改了哪些文件
git add -A
git commit -m "描述这次改了什么"
git push
```

---

## 这些已经被 .gitignore 排除（千万别硬加进去）

| 路径 | 为什么 |
| --- | --- |
| `.cache/`（835MB） | 截图脚本用的浏览器缓存，传上去会被 GitHub 拒（单文件/仓库体积限制） |
| `shots/`（96MB） | 本地调试截图 |
| `build/`、`*.exe`、`*.obj` | 编译产物，别人 clone 后自己编就行 |
| `提交/`、`*.zip` | 打包好的提交副本，内容和源码重复 |
| `*.genie`、`.workbuddy/` | 本地工具的内部标记 |

如果误把大文件提交了，用这个补救：

```bash
git rm --cached -r .cache        # 只从 git 里移除，不动磁盘文件
git commit -m "移除误提交的缓存"
git push
```

> 已经推上去的历史里如果含大文件，需要 `git filter-repo` 或 BFG 清理，
> 否则仓库体积会一直背着它。本项目初始化时就排除了，不会遇到。

---

## 顺手可以做的两件事

1. **加个开源协议**：GitHub 仓库页 → Add file → Create new file → 输入 `LICENSE`，
   会提示选模板（MIT 最省事）。
2. **把线上试玩链接放到仓库简介**：仓库页右上角 ⚙️ → Website 填
   `https://vertical-rift.app.workbuddy.host/?sharecode=RGIKXZRJOA`，
   再在 Topics 里加 `moba` `cpp17` `webassembly` `game`，别人更容易搜到。
