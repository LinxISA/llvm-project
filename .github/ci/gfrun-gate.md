# gfrun TADD 数值冒烟

## main：标准模型执行

`gfrun-main` 在预检和工具链构建成功后独立调度。它使用同轮工具链，按服务器配置检出 SuperNPUBench，只构建 `tadd_fp32_16x16.elf`（`res_check=on`），并校验源码版本、工具链和 ELF 的校验和，不消费 Bench Job 的产物。两个 Job 各自解析配置分支头；如需使用完全相同的 Bench 版本，可在服务器配置中固定 SHA。模型任务按服务器配置构建 `gfrun`，单 PE 执行；要求退出码为 `0`、标准完成行报告 `R2=0`，且日志无非法指令、断言失败或死锁。TADD 和模型的构建日志、实际 SHA、执行日志、退出码及校验和仅留在服务器。

`main-gate-result` 等待本轮全部 Job 结束，只要求 `pre-check` 和 `build-toolchain` 成功。Bench 编译和 `gfrun-main` 失败时显示红色并保留诊断，但不影响主门禁判定。Bench 失败不会跳过 gfrun；若 gfrun 自己也无法生成有效的 TADD ELF，则该 Job 报告失败。`dev-llvm15_56` 的分支保护应将 `main-gate-result` 设为必过检查，不单独要求 Bench、gfrun、lit 或 ASL 通过；如需管理员也遵守，启用禁止绕过。

`LinxISA/SuperScalarModel` 是私有仓。自有 Runner 从 `/home/llvm-gate/ci/models/SuperScalarModel/.git` 浅拉取模型源码，在独立临时目录中构建。`commit` 为 `null` 或省略时拉取本地仓的目标分支头；指定 SHA 时拉取并校验该提交。门禁不更新本地模型仓，管理员需要同步私有远端，保证配置的分支或提交可用。

- lit 是独立的观察任务：PR 默认开启，设 `MAIN_RUN_LIT=false` 可关闭；手动运行用 `run_lit` 选择。四套 LinxV5 测试不再使用历史失败名单，完整记录本轮失败与诊断；任务报红不影响 `main-gate-result`。
- ASL 是补充验证：main 默认不跑，可用仓库变量 `ENABLE_MAIN_ASL=true` 开启，不影响汇总。

### 当前版本策略与待核实的联调组合

| 项目 | 当前 CI 使用 | 待确认 |
| --- | --- | --- |
| 构建仓与组件 | 构建仓跟随 `main`；组件随 `init-src`，预期为 musl `linx`、TileOP `linx`、jemalloc `linx`、Linux `main`；每轮记录实际 SHA，不自动使用 PR 同名分支。 | 给出 `linx-toolchain-build`、musl、TileOP、jemalloc、Linux 的一套已联调提交 SHA，用于填入 `tracks.main.toolchain_build` 和 `tracks.main.components`。 |
| SuperNPUBench | 跟随 `main`。编译覆盖 TADD、MatMul、FA、ReduceMax、Top-K；模型执行先覆盖 TADD。 | 验证主线启动路径与被测工具链是否兼容。 |
| SuperScalarModel | 默认跟随服务器本地模型仓的 `main`，也可按 SHA 固定。 | 验证模型与当前工具链及 Bench 的组合。 |
