# meta-acme：acme-bmc platform bring-up

`acme-bmc` 是以 AST2600 EVB 為基礎的訓練用 machine，全程在 QEMU `ast2600-evb` 上執行。
逐步教學、觀念與口頭題答案在 [docs/tutorial.md](docs/tutorial.md)。

```text
QEMU TMP105 → hwmontempsensor → D-Bus → phosphor-pid-control
                                          │ PWM      ↑ RPM
                                          └→ acme-fansim
```

## 重現步驟

Build 主機需為 Linux，checkout 的 owner 必須是執行 build 的一般使用者（不可用 root）。

```bash
sudo apt install git gcc g++ make file wget gawk diffstat bzip2 cpio chrpath zstd lz4 locales qemu-system-arm
```

```bash
sudo locale-gen en_US.UTF-8
```

```bash
./meta-acme/scripts/gen-signing-key.sh
```

```bash
. setup acme-bmc
```

```bash
bitbake obmc-phosphor-image
```

在 build 目錄（`build/acme-bmc`）開機：

```bash
../../meta-acme/scripts/run-qemu.sh tmp/deploy/images/acme-bmc/obmc-phosphor-image-acme-bmc.static.mtd
```

開機完成後，在另一個 terminal 從 repo 根目錄執行測試（帳密 `root` / `0penBmc`）：

```bash
ssh-copy-id -p 2222 root@localhost
```

```bash
./meta-acme/scripts/thermal_test.py
```

## 內容

| 路徑 | 用途 |
| --- | --- |
| `conf/machine/acme-bmc.conf` | machine 定義：dtb、U-Boot、flash 大小、選用哪一套 sensor/fan stack |
| `recipes-kernel/linux/` | 帶入 `aspeed-bmc-acme-bmc.dts` 的 patch |
| `recipes-phosphor/configuration/` | entity-manager JSON：Inlet、Outlet 與 threshold |
| `recipes-phosphor/sensors/` | 只開 hwmontempsensor；service 停止時觸發 failsafe |
| `recipes-phosphor/fans/` | phosphor-pid-control 的 `config.json` 與啟動順序 |
| `recipes-acme/acme-fansim/` | 虛擬風扇 service（C++ / sdbusplus）與 unit test |
| `scripts/` | 產生簽章 key、啟動 QEMU、端對端測試 |

## 驗證狀態

基準 commit：openbmc `f64d1417`。所有套件都已由 Yocto 編譯完成，**但 image 尚未組出
（停在 `do_rootfs`），也沒有在 guest 上跑過 OpenBMC userspace**。

| 項目 | 狀態 |
| --- | --- |
| `. setup acme-bmc`、全部 3175 個 recipe parse、bbappend 套用 | 已驗證，0 error |
| `bitbake -n obmc-phosphor-image`（dry run），解出 5937 個 task 的相依關係 | 已驗證，0 error；dry run 不會真的編譯 |
| dts 編譯、開機後 `model`、MTD 分割、I2C bus 編號 | 已驗證，用 Linux 6.8 + openbmc g6 defconfig 在 QEMU 8.2.2 開機 |
| 兩顆 TMP105 動態掛載，`qom-set 85000` 後 guest 讀到 `85000` | 已驗證，同上 |
| 風扇轉速模型 | 已驗證，8 個 unit test |
| `thermal_test.py` 的判斷邏輯 | 已驗證，真 QEMU + 模擬的 guest，含 4 種故障情境 |
| dts patch 套用到 mainline v6.18，且節點仍叫 `lm75@4d` | 已驗證 |
| dts patch 套用到 openbmc 的 kernel fork（6.18.68），kernel 與 dtb 編譯完成 | 已驗證 |
| `acme-fansim` 對 pinned 版 sdbusplus 編譯，D-Bus 介面、RPM、故障注入 | 已驗證，在 x86 host 上以 GCC 14 編譯並用私有 D-Bus daemon 執行 |
| `acme-fansim` 以 Yocto 交叉編譯並通過 package QA | 已驗證 |
| `acme-fansim` 由 systemd 自動啟動與重啟 | **未驗證** |
| entity-manager、hwmontempsensor、swampd、Redfish 的實際行為 | **未驗證** |

## 除錯紀錄

**現象**：`bitbake` 第一次因缺 locale 失敗，補上 locale 後改成
`ModuleNotFoundError: No module named 'pysh'`，連 `bitbake -p` 都無法執行。

**查了什麼**：

1. 同一份 bitbake 換 Python 3.12 import 卻正常，一度懷疑是 Python 3.13 的問題。
2. traceback 指向 `lib/bb/pysh/pyshyacc.py`：找得到 `pyshtables` 就走 `else` 分支，
   找不到才重新產生。所以第一次與第二次執行走的是不同路徑，與 Python 版本無關。
3. 該檔在 `lib/bb/pysh/` 不可寫時，會把 `pyshtables.py` 寫到目前目錄。

**根因**：checkout 的 owner 是 root，build 用的是一般使用者。第一次執行把
`pyshtables.py` 寫進 build 目錄，第二次就從那裡 import 成功，走進會失敗的分支。

**解法**：讓 build 使用者擁有 checkout，並刪掉舊的 build 目錄。
