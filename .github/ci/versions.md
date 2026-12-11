# 门禁版本配置

主线门禁的版本配置由管理员维护在服务器 `/home/llvm-gate/config/versions.json`，需确保 `llvm-ci` 可读。`build-toolchain` 在构建前创建本轮快照，后续步骤使用该快照或从中解析出的工作流输出。

| 修改内容 | JSON 字段 |
| --- | --- |
| SuperNPUBench | `tracks.main.supernpubench.commit` 为 40 位 SHA 时固定提交；为 `null` 或省略时，每轮拉取远端 `ref` 的分支头 |
| 工具链配套仓 | `tracks.main.toolchain_build`、`tracks.main.components` |
| SuperScalarModel | 正式门禁从服务器本地模型仓取源码。`tracks.main.superscalar_model.commit` 为 40 位 SHA 时使用该提交；为 `null` 或省略时，使用本地仓中 `branch` 的分支头。模型仓由管理员从私有远端同步 |
| ASL 模型、规范和解释器 | `common.asl`：与 ASL 模型的锁文件及 bootstrap 版本一起更新 |
| 镜像名称、标签、基础镜像及 OCaml 依赖 | `common.ci_environment` |

`tracks.main.toolchain_build.commit: null` 表示跟随该项配置的 `branch`。未固定的组件由构建仓的 `init-src` 决定来源和分支；配置了组件固定版本时，构建脚本核对分支并检出指定 SHA。门禁不会按 PR 的源分支名选择配套仓分支。LLVM 使用本轮被测提交。

`asl-model-joint-gate` 启用时使用管理员提供的预构建镜像，仓库变量 `CI_IMAGE` 可覆盖默认镜像地址。即使未启用该任务，版本解析器仍要求 `common.asl` 和 `common.ci_environment` 存在并通过校验。

可在能读取服务器配置的检出目录中用以下命令查看解析结果；配置格式不正确时会退出并报告错误：

```sh
python3 .github/ci/resolve_versions.py track main
python3 .github/ci/resolve_versions.py pins main
python3 .github/ci/resolve_versions.py image
```

每轮工具链产物的 `source-versions.txt` 记录实际检出的源码提交。完整版本快照仅留在服务器，供同一轮 gfrun 使用。

## 示例

```json
{
  "schema_version": 1,
  "common": {
    "superscalar_model": {
      "repository": "https://github.com/LinxISA/SuperScalarModel.git"
    },
    "asl": {
      "model_commit": "8dd7dcc48d3b9bd8785ada32ca67fe669914cfff",
      "spec_commit": "3d454919fb284e1cf07cab9ec00974cf17b87456",
      "aslref_commit": "5873cbb69312d92b4b97131cff840ec621b12ddf",
      "architecture_version": "0.58.7"
    },
    "ci_environment": {
      "base_image": "ubuntu:24.04",
      "image_name": "llvm-ci",
      "image_tag": "latest",
      "ocaml": "5.2.1",
      "dune": "3.21.1",
      "menhir": "20250912",
      "ocamlfind": "1.9.8",
      "zarith": "1.14"
    },
    "with_target": "linx64v5-linux-musl",
    "clang_triple": "linx64v5-unknown-linux-musl"
  },
  "tracks": {
    "main": {
      "toolchain_build": {
        "branch": "main",
        "commit": null
      },
      "components": {},
      "superscalar_model": {
        "branch": "main",
        "commit": null
      },
      "supernpubench": {
        "ref": "main",
        "commit": null
      },
      "note_check": "bypass"
    }
  }
}
```
