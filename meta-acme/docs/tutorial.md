# acme-bmc bring-up 教材

讀者設定：會 C++ 和 Linux 指令，懂控制與訊號處理，但沒碰過韌體與 BMC。

每一關的結構相同：**觀念 → 步驟 → 驗收 → 會踩的坑 → 口頭題**。解答都已在 `meta-acme/`，
建議先照步驟自己做一次，再對照檔案。

標示說明：

- 沒有標記：在這份 repo 找得到依據，或已實測。
- **［待確認］**：來自對 upstream 專案的了解，尚未對照該版原始碼或在 guest 上實測。
  旁邊會寫怎麼確認。

整體驗證狀態見 [README](../README.md#驗證狀態)。

## 0. 先修正題目的五個地方

題目自己註明「尚未實際 build 和執行過」。照原文做會遇到以下問題：

| # | 題目的說法 | 實際情況 | 處理 |
| --- | --- | --- | --- |
| 1 | `. setup evb-ast2600` 後直接 build | 會在最後的簽章步驟失敗。`image_types_phosphor.bbclass` 拒絕用 repo 內公開的 `OpenBMC.priv` 簽章，而 `evb-ast2600.conf` 沒有設定自己的 key | 產生自己的 key（任務 1） |
| 2 | EVB image「不一定含」所需套件 | 確定不是用這套。`phosphor-defaults.inc` 的預設是 `phosphor-hwmon`、`phosphor-inventory-manager`、`phosphor-fan-control` | 在 machine conf 換掉（任務 2） |
| 3 | 沒提初始溫度 | QEMU 的 TMP105 開機後是 **0°C**。`-device` 加 `temperature=30000` 不會報錯，但 reset 會清成 0 | 開機後用 `qom-set` 設定；不要設 lower threshold |
| 4 | 停掉溫度 service 就會進 failsafe | 不會自動發生。溫度固定時沒有 D-Bus signal，與 service 停止看起來一樣 | 用 systemd 通知（任務 5） |
| 5 | `writePath` 要填風扇 sensor 的完整 path | 只在本題成立，因為 `FanPwm` 放在同一個 object。repo 內 Meta 的平台是寫到 `/xyz/openbmc_project/control/fanpwm/...` | 記住規則：`writePath` 是「有 `Control.FanPwm` 的那個 object」 |

## 1. 一張圖看懂

BMC 是主機板上獨立的小電腦，主機關機時它仍在運作，負責監控溫度、控制風扇、遠端管理。
它跑完整的 Linux，各功能是獨立的 process，彼此只透過 D-Bus 溝通。

| 你熟悉的概念 | 本題對應 |
| --- | --- |
| 感測器輸入 | TMP105，經 I2C 由 kernel driver 讀出 |
| 資料匯流排 / message bus | D-Bus：object 有 property，改變時發 signal |
| 控制器 | `phosphor-pid-control`（執行檔叫 `swampd`） |
| 受控體（plant） | `acme-fansim`，一階低通系統 |

一筆溫度的旅程：

```text
QEMU TMP105 ─I2C→ kernel lm75 driver ─/sys/class/hwmon→ hwmontempsensor
  ─D-Bus Sensor.Value→ swampd ─D-Bus FanPwm.Target→ acme-fansim ─D-Bus Sensor.Value(RPM)→ swampd
```

除錯時就沿這條線由左往右，一段一段確認數值斷在哪裡。

## 任務 1：Build 與開機

### 觀念

- **Yocto / bitbake**：從原始碼做出整個 Linux image 的 build system。recipe（`.bb`）描述怎麼
  build 一個套件，layer（`meta-*`）是一組 recipe 與設定。
- **Flash image**：一個 64 MB 的檔案，內容等同燒進 SPI flash 的每個 byte。

### 步驟

1. 安裝套件。`locales` 不在 openbmc README 的清單裡，但缺 `en_US.UTF-8` 時 bitbake server
   起不來。

   ```bash
   sudo apt install git gcc g++ make file wget gawk diffstat bzip2 cpio chrpath zstd lz4 locales qemu-system-arm
   ```

   ```bash
   sudo locale-gen en_US.UTF-8
   ```

2. 用一般使用者 clone 並固定 commit。

   ```bash
   git checkout f64d1417738ea330e0e36719642e76e117fcb1c4
   ```

3. 產生自己的簽章 key（每台主機一次）。

   ```bash
   ./meta-acme/scripts/gen-signing-key.sh
   ```

4. 建立 build 目錄。`. setup` 會把目前的 shell 切到 `build/evb-ast2600`。

   ```bash
   . setup evb-ast2600
   ```

5. 讓 EVB build 使用這把 key。改的是自己的 build 目錄，不是 upstream 檔案。

   ```bash
   echo 'SIGNING_KEY = "${HOME}/.config/acme-bmc/acme-dev.priv"' >> conf/local.conf
   ```

6. 開始 build。

   ```bash
   bitbake obmc-phosphor-image
   ```

7. 開機。用副本開，因為 QEMU 會把 guest 的寫入存回檔案。

   ```bash
   cp tmp/deploy/images/evb-ast2600/obmc-phosphor-image-evb-ast2600.static.mtd /tmp/evb.mtd
   ```

   ```bash
   qemu-system-arm -M ast2600-evb -nographic -drive file=/tmp/evb.mtd,format=raw,if=mtd -net nic -net user,hostfwd=::2222-:22,hostfwd=::2443-:443
   ```

   離開 QEMU 按 `Ctrl-a x`；切換到 QEMU monitor 按 `Ctrl-a c`。

### 驗收

帳號 `root`，密碼 `0penBmc`（第一個字是數字 0）。

```bash
ssh -p 2222 root@localhost
```

```bash
curl -k -u root:0penBmc https://localhost:2443/redfish/v1/Managers/bmc
```

### 會踩的坑

| 現象 | 原因 |
| --- | --- |
| `SIGNING_KEY is the in-repo OpenBMC.priv...` | 沒做步驟 3、5 |
| `Please make sure locale 'en_US.UTF-8' is available` | 沒做 `locale-gen` |
| `No module named 'pysh'` | checkout 不屬於 build 使用者，見 README 除錯紀錄 |
| Redfish 剛開機時連不上 | bmcweb 還沒起來，等 console 出現 login 後再試 |

### 口頭題：U-Boot、kernel、rootfs 在 flash 的哪裡？

| 區段 | Offset | 大小 | 內容 |
| --- | --- | --- | --- |
| u-boot | 0 | 896 KB | 前 64 KB 是 SPL，之後是 U-Boot 本體 |
| u-boot-env | 0xE0000（896 KB） | 128 KB | U-Boot 環境變數 |
| kernel | 0x100000（1 MB） | 9 MB | FIT image：kernel + device tree + initramfs |
| rofs | 0xA00000（10 MB） | 32 MB | 唯讀 rootfs（squashfs） |
| rwfs | 0x2A00000（42 MB） | 22 MB | 可寫區（jffs2），疊在 rofs 上 |

參考答案：「CPU 上電後從 flash 開頭執行 SPL，SPL 載入 U-Boot，U-Boot 從 1 MB 處載入 FIT
image。kernel 用裡面的 initramfs 起步，再掛載 10 MB 處的唯讀 squashfs 當 rootfs，並把
42 MB 處的 jffs2 用 overlay 疊上去，所以修改能保存，而清掉 rwfs 就回到出廠狀態。」

這個 layout 寫在**兩個地方且必須一致**：build 端的 `FLASH_*_OFFSET`
（`meta-phosphor/classes/image_types_phosphor.bbclass` 的 `:flash-65536`），以及 kernel 端 dts
include 的 `openbmc-flash-layout-64.dtsi`。guest 內用 `cat /proc/mtd` 對照。

## 任務 2：新增 platform

### 觀念

| 檔案 | 回答的問題 | 誰讀它 |
| --- | --- | --- |
| machine conf | 這塊板子要 build 什麼：哪個 dtb、哪個 U-Boot、flash 多大、裝哪些套件 | bitbake，build time |
| bbappend | 別人的 recipe 要怎麼為我調整，而不改原檔 | bitbake，build time |
| device tree | 板子上有哪些硬體、接在哪個位址 | kernel，開機時 |

Device tree 存在的原因：PC 的 PCIe 可以列舉裝置，但 I2C、SPI 這類匯流排不行，必須有人告訴
kernel「bus 8 的 0x4d 有一顆 sensor」。

### 步驟

1. **Layer 骨架**：`conf/layer.conf` 註冊 layer。`setup` 靠搜尋
   `meta-*/**/conf/machine/<name>.conf` 找到 machine，並要求同一個 `conf/` 下有
   `templates/default/bblayers.conf.sample`，且內容包含 `meta-phosphor`。

2. **Machine conf**：從 `evb-ast2600.conf` 開始，改兩類東西。
   - `KERNEL_DEVICETREE` 指到自己的 dtb。U-Boot 沿用 EVB，因為 QEMU 模擬的就是 EVB。
   - 四個 `VIRTUAL-RUNTIME_*`，換成 entity-manager 這一套。`VIRTUAL-RUNTIME` 可以理解成
     「介面」，由 machine 選擇實作。

3. **Device tree**：include EVB 的 dts，只寫差異。

   ```dts
   #include "aspeed-ast2600-evb.dts"

   / {
       model = "ACME BMC";
       compatible = "acme,acme-bmc", "aspeed,ast2600-evb", "aspeed,ast2600";
   };

   &i2c8 {
       /delete-node/ lm75@4d;
   };
   ```

   刪除 `lm75@4d` 是設計選擇：EVB 已靜態宣告 Inlet，但任務 3 要由 entity-manager 描述它。
   一顆裝置只留一個 owner，之後改設定才不會有兩份互相矛盾的來源。

4. **產生 patch**。正規做法是讓 devtool 取出 kernel 原始碼：

   ```bash
   devtool modify linux-aspeed
   ```

   在 `workspace/sources/linux-aspeed` 新增 dts、在
   `arch/arm/boot/dts/aspeed/Makefile` 加一行，commit 後輸出：

   ```bash
   git format-patch -1
   ```

5. **bbappend 帶入 patch**：

   ```bitbake
   FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"
   SRC_URI:append:acme-bmc = " file://0001-ARM-dts-aspeed-Add-ACME-BMC.patch"
   ```

   - `:=` 必須立刻展開，否則 `THISDIR` 會變成別的目錄。
   - `:append` 不會自動補空白，字串開頭的空白不能省。
   - `:acme-bmc` 讓設定只對這台 machine 生效。

6. 先確認設定，再花時間 build：

   ```bash
   . setup acme-bmc
   ```

   ```bash
   bitbake-layers show-appends
   ```

   ```bash
   bitbake obmc-phosphor-image
   ```

### 驗收

```bash
cat /proc/device-tree/model
```

應顯示 `ACME BMC`。

### 會踩的坑

- **Patch 套不上**：附的 patch 可乾淨套用到 mainline v6.18，但 openbmc 用的是自己的 kernel fork。
  若 `do_patch` 失敗，用步驟 4 重新產生。升級 kernel 時也要確認 EVB dts 裡節點仍叫 `lm75@4d`，
  因為 `/delete-node/` 刪除不存在的名稱時不會報錯。
- **預設的 `phosphor-fan-monitor`**：packagegroup 寫死了它，會與 swampd 那一套並存，所以用
  bbappend 的 `:remove:acme-bmc` 拿掉。

## 任務 3：溫度 sensor

### 觀念

- **hwmon**：kernel 統一的 sensor 介面。driver 把讀值放在
  `/sys/class/hwmon/hwmonN/temp1_input`，單位是 m°C。
- **entity-manager**：讀 JSON，把「板子上有什麼」放上 D-Bus。
- **hwmontempsensor**（屬於 `dbus-sensors`）：讀那份描述，找到對應的 hwmon，發布溫度。

與 device tree 的差別：device tree 在開機時固定；entity-manager 可依實際偵測到的板卡決定載入
哪份 JSON，適合可插拔、多種 SKU 的 server。本題只有一塊板，所以 `"Probe": "TRUE"` 表示永遠載入。

### 步驟

1. JSON 在 `recipes-phosphor/configuration/entity-manager/acme-bmc.json`，單顆的重點：

   ```json
   {
       "Address": "0x48",
       "Bus": 3,
       "Name": "Outlet",
       "Type": "TMP75",
       "Thresholds": [
           { "Direction": "greater than", "Name": "upper critical", "Severity": 1, "Value": 80 },
           { "Direction": "greater than", "Name": "upper non critical", "Severity": 0, "Value": 75 }
       ]
   }
   ```

   - `Type` 用 `TMP75`：TMP105 與它的溫度暫存器相容，實測以 `tmp75` 掛載可正確讀值。
   - `Severity` 1 是 critical，0 是 warning。
   - critical 設 80：高於任務 5 的 70°C，低於測試用的 85°C。

2. QEMU 加上 Outlet，直接用 `scripts/run-qemu.sh`。

### 驗收

先由底層往上確認。guest 內：

```bash
i2cdetect -l
```

```bash
grep . /sys/class/hwmon/hwmon*/name /sys/class/hwmon/hwmon*/temp1_input
```

```bash
busctl get-property xyz.openbmc_project.HwmonTempSensor /xyz/openbmc_project/sensors/temperature/Outlet xyz.openbmc_project.Sensor.Value Value
```

QEMU monitor（`Ctrl-a c`）：

```text
info qtree
qom-set outlet temperature 85000
```

再讀一次 `Value` 應為 85，接著看 alarm：

```bash
busctl get-property xyz.openbmc_project.HwmonTempSensor /xyz/openbmc_project/sensors/temperature/Outlet xyz.openbmc_project.Sensor.Threshold.Critical CriticalAlarmHigh
```

Redfish 先列出 chassis，再查 `Sensors`。名稱中的空白會變成底線 **［待確認：以列出的結果為準］**：

```bash
curl -k -u root:0penBmc https://localhost:2443/redfish/v1/Chassis
```

```bash
curl -k -u root:0penBmc https://localhost:2443/redfish/v1/Chassis/ACME_BMC_Board/Sensors
```

### 卡住時怎麼縮小範圍

| 哪一層沒有 | 檢查 |
| --- | --- |
| `/sys/bus/i2c/devices/3-0048` | entity-manager 是否載入 JSON：`journalctl -u xyz.openbmc_project.EntityManager` |
| 有 device 沒有 hwmon | driver 沒 bind：`dmesg`，或 `CONFIG_SENSORS_LM75` |
| 有 hwmon 沒有 D-Bus | `journalctl -u xyz.openbmc_project.hwmontempsensor`，核對 JSON 的 Bus、Address、Type |
| 有 D-Bus 沒有 Redfish | sensor 與 chassis 的 association，核對 JSON 最外層的 `Type: Board` |

想把 kernel 與 OpenBMC userspace 分開檢查，可在 guest 手動掛載，這和 entity-manager 做的事相同
（已由 entity-manager 掛載時會回報裝置已存在）：

```bash
echo tmp75 0x48 > /sys/bus/i2c/devices/i2c-3/new_device
```

## 任務 4：虛擬風扇 acme-fansim

### 觀念

- **D-Bus 四個座標**：bus name（哪個 process）、object path（哪個東西）、interface（哪組功能）、
  property。`busctl` 的參數就是這個順序。
- **sdbusplus**：OpenBMC 的 C++ D-Bus library。本題用它的 asio 介面。
- **單執行緒 async**：D-Bus 請求與計時器都由同一個 `io_context` 依序執行，因此不需要 mutex。
  代價是任何 callback 都不能阻塞，例如不能 `sleep`。

### 設計

| 檔案 | 責任 |
| --- | --- |
| `src/fan_model.hpp` | 純數學模型，不碰 D-Bus，可在 host 上測 |
| `src/main.cpp` | 把模型接上 D-Bus 與計時器 |
| `test/fan_model_test.cpp` | 模型的 unit test |

模型是一階系統，每 250 ms 以實際經過時間 `dt` 更新：

```text
goal   = Target / 255 × 12000
rpm   += (goal − rpm) × (1 − exp(−dt / τ))，τ = 2 s
```

題目的「約 2 秒的延遲」有兩種解讀，這裡取**時間常數 2 秒**：2 秒到 63%，約 6 秒到 95%。若 mentor
要的是 2 秒內到位，把 `tau` 改成 0.67 秒左右即可。

四個刻意的決定：

1. **用解析解而非 `rpm += k × 誤差`**：結果與 tick 長度無關，計時器延遲時也不會失真。
2. **開機預設 Target 為 255**：沒人控制時全速。太吵比過熱安全。
3. **差距小於 1 RPM 就貼齊**：數值不再變動，也就不再發 signal。
4. **最後才 `request_name`**：systemd（`Type=dbus`）把取得名稱視為啟動完成，此時所有 object 都已存在。

每顆風扇的 object `/xyz/openbmc_project/sensors/fan_tach/fan{0,1}`：

| Interface | Property | 用途 |
| --- | --- | --- |
| `xyz.openbmc_project.Sensor.Value` | `Value` | 目前 RPM |
| `xyz.openbmc_project.Control.FanPwm` | `Target`（uint64，0–255） | 超出範圍回 D-Bus error |
| `xyz.openbmc_project.State.Decorator.OperationalStatus` | `Functional` | 故障時為 false |
| `com.acme.FanSim.Fault` | `Enabled` | 寫 true 注入故障 |

### 步驟

1. 先在 host 上跑模型測試，不需要 Yocto，幾秒就有結果。

   ```bash
   sudo apt install meson ninja-build libgtest-dev
   ```

   ```bash
   meson setup /tmp/fansim-test meta-acme/recipes-acme/acme-fansim/acme-fansim/source -Ddaemon=disabled
   ```

   ```bash
   meson test -C /tmp/fansim-test -v
   ```

2. 用 devtool 開發：改原始碼、只 build 這個套件、直接丟進執行中的 QEMU，不必重做 image。

   ```bash
   devtool modify acme-fansim
   ```

   ```bash
   devtool build acme-fansim
   ```

   ```bash
   devtool deploy-target -c -P 2222 acme-fansim root@localhost
   ```

   ```bash
   ssh -p 2222 root@localhost systemctl restart xyz.openbmc_project.AcmeFanSim
   ```

   deploy 前先停掉 service，否則可能因執行檔使用中而失敗。完成後把修改寫回 layer：

   ```bash
   devtool finish acme-fansim meta-acme
   ```

3. Recipe 重點：`inherit systemd` 搭配 `SYSTEMD_SERVICE` 會在 image 裡 enable service；unit 的
   `Restart=always` 負責被 kill 後重啟。

### 驗收

guest 內，設定 PWM 後看 RPM 逐漸接近 6024（128 / 255 × 12000）。swampd 執行中會覆寫 PWM，先停掉：

```bash
systemctl stop phosphor-pid-control
```

```bash
busctl set-property xyz.openbmc_project.AcmeFanSim /xyz/openbmc_project/sensors/fan_tach/fan0 xyz.openbmc_project.Control.FanPwm Target t 128
```

```bash
busctl get-property xyz.openbmc_project.AcmeFanSim /xyz/openbmc_project/sensors/fan_tach/fan0 xyz.openbmc_project.Sensor.Value Value
```

注入故障：

```bash
busctl set-property xyz.openbmc_project.AcmeFanSim /xyz/openbmc_project/sensors/fan_tach/fan1 com.acme.FanSim.Fault Enabled b true
```

自動重啟：

```bash
systemctl kill -s KILL xyz.openbmc_project.AcmeFanSim
```

```bash
systemctl status xyz.openbmc_project.AcmeFanSim
```

## 任務 5：閉迴路

### 觀念

`swampd` 是兩層架構：

```text
Outlet 溫度 → stepwise 查表 ┐
                            ├ 取最大值 → fan loop → PWM → 兩顆風扇
Inlet 溫度  → stepwise 查表 ┘
```

- **Thermal loop**：每個溫度各算一個需求（0–100%），zone 取最大值，由最需要散熱的 sensor 決定。
- **Fan loop**：本題 `feedFwdGainCoeff` 為 1、PID 係數全為 0，等於把需求直接當 PWM，是**開迴路前饋**。
  repo 內多個量產平台也這樣設，因為 PWM 對 RPM 的關係穩定，而外層溫度才是真正要控制的量。

這裡的「閉迴路」在真實機器上經由氣流降溫而閉合。QEMU 的溫度由你手動指定，風扇轉快不會降溫，所以本題
驗證的是**控制方向與異常反應**，無法驗證穩定度或調整 PID 參數。

### 步驟

設定檔是 `recipes-phosphor/fans/phosphor-pid-control/config.json`。

1. **Sensor**：`readPath` 是讀值的 object；風扇另有 `writePath`。`min` 0、`max` 255 表示把百分比換算到
   0–255。風扇設 `ignoreDbusMinMax: true`，讀到的就是原始 RPM，不會被 `MaxValue` 正規化。

2. **Outlet 曲線**：

   | 溫度 ≥ | 30 | 40 | 50 | 60 | 70 |
   | --- | --- | --- | --- | --- | --- |
   | PWM % | 30 | 40 | 55 | 70 | 85 |

   最高只到 85%，刻意與 failsafe 的 100% 區分。看到 255 就知道是 failsafe，不是正常控制。

3. **Failsafe**：`failsafePercent` 為 100。

### 重點：為什麼停掉 service 不會自動進 failsafe

swampd 被動接收 D-Bus signal，而 signal 只在**數值改變**時發出。於是下面兩件事在 swampd 看來完全相同：

- 溫度穩定在 30°C，沒有新 signal
- hwmontempsensor 已停止，沒有新 signal

設定 `timeout` 會讓前者被誤判成故障，QEMU 的溫度完全固定，一定會發生。溫度 sensor **省略**
`timeout` 時預設是 2 秒（`sensors/sensor.hpp` 的 `getDefaultTimeout`），所以必須明確寫 `timeout: 0`，
repo 內的平台也是如此。偵測 service 停止改由 systemd 負責：

| 事件 | 機制 | 結果 |
| --- | --- | --- |
| hwmontempsensor 停止或 crash | drop-in 的 `ExecStopPost` 重啟 swampd | swampd 重啟後找不到 sensor，進 failsafe |
| hwmontempsensor 恢復 | `acme-thermal-rearm.service` 等 sensor 出現後再重啟 swampd | 回到正常控制 |
| 開機時 sensor 還沒好 | 同上 | 先 failsafe，之後正常 |

第一列依賴 `PACKAGECONFIG` 的 `handle-missing-object-paths`：啟動時找不到的 sensor 會被建成
「已故障」，而不是讓 swampd 建不起控制迴路。

第二列不能省。用 `config.json` 時，swampd 只在啟動時找一次 sensor；監看 D-Bus 上 sensor 重新出現的
程式碼只在另一種模式（從 entity-manager 讀 PID 設定）才會執行。

swampd 判定 sensor 故障的條件（`dbus/dbuspassive.cpp` 的 `getFailReason`）中，本題會遇到的有：

| 條件 | journal 顯示的原因 | 本題情境 |
| --- | --- | --- |
| object 不在 D-Bus 上 | `Sensor D-Bus object missing` | 停掉 hwmontempsensor |
| critical alarm 為 true | `Sensor threshold asserted` | Outlet 85°C，PWM 變 255 |
| `Functional` 為 false | `Sensor not functional` | 注入風扇故障，另一顆全速補償 |

任一 sensor 故障，整個 zone 就進 failsafe，PWM 取「正常計算值」與 `failsafePercent` 的較大者。

### 驗收

```bash
journalctl -u phosphor-pid-control -f
```

1. monitor 執行 `qom-set outlet temperature 30000`，再改成 `70000`，PWM 約由 76 升到 216，改回後下降。
2. `systemctl stop xyz.openbmc_project.hwmontempsensor`，PWM 變成 255。
3. 注入 fan1 故障後，swampd 的 journal 會出現 `Fail sensor: fan1, reason: Sensor not functional`。
   也可以用以下方式辨識：

   ```bash
   journalctl -u xyz.openbmc_project.AcmeFanSim | grep fault
   ```

   ```bash
   busctl get-property xyz.openbmc_project.AcmeFanSim /xyz/openbmc_project/sensors/fan_tach/fan1 xyz.openbmc_project.State.Decorator.OperationalStatus Functional
   ```

### 卡住時怎麼縮小範圍

先讀 PWM `Target`，判斷問題在 swampd 之前或之後：

| 現象 | 可能原因 |
| --- | --- |
| PWM 一直是 255 | failsafe。看 swampd 的 journal，再確認兩顆溫度 sensor 都存在 |
| PWM 一直是 76 | 溫度沒進來，或仍在 30% 下限。先讀 Outlet 的 `Value` |
| swampd 反覆重啟 | JSON 格式錯誤，或 path 找不到 |
| PWM 有變、RPM 不變 | `acme-fansim` 的問題，用任務 4 的方法單獨測 |

## 任務 6：整合測試與展示

`scripts/thermal_test.py` 在 host 執行，經 QMP（QEMU 的 JSON 控制介面）改溫度，經 SSH 讀 D-Bus。

| 測試 | 情境 |
| --- | --- |
| `test_pwm_follows_temperature` | 30 → 70 → 30°C，PWM 與 RPM 跟隨，且不是 failsafe |
| `test_critical_alarm` | 85°C 觸發，30°C 解除 |
| `test_failsafe_when_sensor_service_stops` | 停 service 進 failsafe，恢復後離開 |
| `test_fan_fault_is_identified` | fan1 故障時只有 fan1 被回報 |

```bash
ssh-copy-id -p 2222 root@localhost
```

```bash
./meta-acme/scripts/thermal_test.py
```

兩個寫法值得注意：用「輪詢直到條件成立或逾時」取代固定 `sleep`；用 `finally` 還原故障，避免一個測試失敗
連累後面的測試。

### Demo 順序建議

1. `cat /proc/device-tree/model` 與 `cat /proc/mtd`：這是我的 platform。
2. 執行 `thermal_test.py`：正常與異常都自動驗證。
3. 手動停掉 hwmontempsensor，說明為什麼 swampd 自己分辨不出來。這是全題最有深度的一點。

### Code review 可能被問的問題

| 問題 | 答案 |
| --- | --- |
| 為什麼不直接改 `evb-ast2600.conf`？ | upstream 更新會衝突，也會影響其他使用者。差異放在自己的 layer 才能獨立維護 |
| 為什麼不用 upstream 的 fansensor？ | 它讀實體 tach 與 PWM 硬體，QEMU 沒有模擬風扇 |
| 為什麼用 entity-manager 而不是把 sensor 寫在 dts？ | sensor 名稱、threshold 是管理資訊，kernel 不需要知道；換 SKU 時也不必重 build kernel |
| `acme-fansim` crash 後會怎樣？ | systemd 重啟它，風扇回到全速，`ExecStartPost` 再重啟 swampd 讓它重寫 PWM |
| 簽章 key 保護什麼？ | 韌體更新檔。BMC 用 image 內的公鑰驗證更新檔，私鑰公開就等於任何人都能簽 |

## 本題沒有涵蓋的部分

U-Boot bring-up、pinmux、GPIO、電源時序與真實散熱迴路都需要實體板。
