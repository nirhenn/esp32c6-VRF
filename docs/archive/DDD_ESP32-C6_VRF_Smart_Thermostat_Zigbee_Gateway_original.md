# Archive notice

> **Superseded, non-authoritative design input.** The content below is preserved verbatim from the user-provided document reviewed on 2026-12-03. Implement from the [canonical multi-zone DDD](../DDD_ESP32-C6_VRF_Multi-Zone_Bridge.md), not this archive.

---

# **Detailed Design Document (DDD): ESP32-C6 VRF Smart Thermostat & Zigbee Gateway**

**Target Hardware:** Waveshare ESP32-C6-Touch-AMOLED-2.16 (ESP32-C6, 512KB SRAM, 16MB NOR Flash, no PSRAM)  
**Target HVAC Interface:** Electra VRF ELVCCI-015 (rebranded Midea CCM-15) via local HTTP XML API  
**Framework:** ESP-IDF v5.2+ (C / FreeRTOS / ZBOSS Zigbee 3.0 / LVGL v9)  
**Intended Consumer:** Agentic AI coding workflows (Claude Code, OpenAI Codex, Cursor)

## **1\. Agentic AI Execution Rules & Guardrails**

Any AI agent implementing this repository must strictly enforce the following invariants. Violating any of these will cause ESP\_ERR\_NO\_MEM panics, watchdog resets, or 802.15.4 mesh dropouts.

> 1. **Base Template Mandate:** Do not initialize peripheral drivers from scratch. Fork Waveshare's official waveshareteam/ESP32-C6-Touch-AMOLED-2.16 (09\_LVGL\_V9\_Test) to inherit verified QSPI (CO5300), I2C touch (CST9220), and PMIC (AXP2101) board support packages (BSP).  
> 2. **Zero Full-Screen Framebuffers:** The ESP32-C6 lacks PSRAM. Allocating a 480 × 480 × 2 byte buffer (\~460KB) will crash the chip immediately. LVGL **must** use LV\_DISPLAY\_RENDER\_MODE\_PARTIAL with a buffer capped at 1/10th of the screen (480 × 48 × 2 bytes \= \~46KB).  
> 3. **Strict Thread Safety:** LVGL is not thread-safe. Every lv\_\* API call originating outside lvgl\_ui\_task must acquire xGuiSemaphore (xSemaphoreTake / xSemaphoreGive).  
> 4. **Non-Blocking UI Callbacks:** Touch event callbacks (lv\_event\_cb) must never execute esp\_http\_client calls directly. They must enqueue a command struct into xCmdQueue and return immediately.  
> 5. **Zigbee End Device (ZED) Only:** Never configure the ZBOSS stack as a Zigbee Router. A Router requires 100% RX duty cycle, which breaks Wi-Fi/802.15.4 software coexistence on a single 2.4 GHz radio.  
> 6. **Flash-Resident Assets:** All custom fonts, icons, and static strings must be declared const so they remain in 16MB NOR Flash rather than consuming internal SRAM.

## **2\. System Architecture & Topology**

The system bridges an IP-based VRF data converter into an existing Zigbee 3.0 home network (enabling control via existing Zigbee wall switches and Apple HomeKit through the existing hub) while providing a local AMOLED touch interface.

### **2.1 Single-Panel vs. Multi-Panel (ESP-NOW) Topology**

The ELVCCI-015 runs an underpowered embedded web server where a single GET /status.xml returns the state of all indoor units (p00–p63). Multiple panels polling it concurrently will cause HTTP timeouts or lockups.

* **Master Panel (CONFIG\_VRF\_ROLE\_MASTER=y):** Runs Wi-Fi STA, polls ELVCCI-015 every 10 seconds, executes HTTP commands, joins the Zigbee network as a ZED, and broadcasts state diffs over **ESP-NOW** to Node panels.  
* **Node Panels (CONFIG\_VRF\_ROLE\_NODE=y):** Do not poll ELVCCI-015. They receive state updates from the Master via ESP-NOW, render their assigned indoor unit (ac\_index) on LVGL, and forward local touch/Zigbee commands to the Master over ESP-NOW.

## **3\. Hardware & SRAM Budget**

### **3.1 Onboard Peripherals**

| Component | Bus | Role in Firmware |
| :---- | :---- | :---- |
| **ESP32-C6** | — | Single-core 32-bit RISC-V (160 MHz), Wi-Fi 6 \+ BLE 5 \+ IEEE 802.15.4 |
| **CO5300 (2.16" AMOLED)** | QSPI | 480×480 RGB565 touch display |
| **CST9220** | I2C | Capacitive touch controller |
| **AXP2101** | I2C | Power management & battery charging |
| **QMI8658 / PCF85063** | I2C | 6-axis IMU (optional wake-on-motion) & RTC |
| **ES8311 / ES7210** | I2S / I2C | Audio codec & dual-mic ADC (reserved for future voice control) |

### **3.2 Internal SRAM Allocation Budget (512KB Total / \~320KB Usable Heap)**

| Subsystem | Target Footprint | Optimization Requirement |
| :---- | :---- | :---- |
| Wi-Fi 6 Stack \+ lwIP | \~45 KB | Dynamic TX buffers (CONFIG\_ESP\_WIFI\_DYNAMIC\_TX\_BUFFER=y), max 32 |
| ZBOSS Zigbee 3.0 (ZED) | \~50 KB | End Device role; minimal neighbor/routing tables |
| LVGL v9 Partial Buffer \+ Heap | \~60 KB | Single 1/10th buffer (46,080 bytes) \+ LV\_MEM\_SIZE \~16 KB |
| FreeRTOS Task Stacks | \~24 KB | Tuned empirically via uxTaskGetStackHighWaterMark() |
| HTTP Client \+ XML Scratch | \~16 KB | Static response buffer; zero dynamic malloc per poll |
| **Safety Headroom** | **\~125 KB** | Absorbs TLS/TCP spikes and prevents heap fragmentation |

## **4\. FreeRTOS Concurrency Model**

| Task Name | Priority | Initial Stack | Core Responsibility |
| :---- | :---- | :---- | :---- |
| **ZBOSS Internal** | 5 (Highest) | Managed by SDK | 802.15.4 MAC/PHY timing, ZCL attribute reads/writes |
| **lvgl\_ui\_task** | 4 | 6144 B | Calls lv\_timer\_handler() under xGuiSemaphore, yields 10ms |
| **espnow\_sync\_task** | 3 | 3072 B | Sends/receives packed vrf\_sync\_packet\_t frames between Master & Nodes |
| **http\_ctrl\_task** | 3 | 4096 B | Blocks on xCmdQueue; sends immediate /ctrl.xml requests on user/Zigbee action |
| **http\_poll\_task** | 2 (Lowest) | 4096 B | Master only. Polls /status.xml every 10,000ms, updates shared state, triggers UI \+ ZCL \+ ESP-NOW sync |

### **Inter-Task Synchronization Primitives**

* SemaphoreHandle\_t xGuiSemaphore: Protects all LVGL calls.  
* SemaphoreHandle\_t xStateMutex: Protects the global ac\_unit\_state\_t g\_ac\_units\[MAX\_VRF\_UNITS\] array.  
* QueueHandle\_t xCmdQueue: Depth 8, carries vrf\_cmd\_t structs from LVGL touch callbacks, Zigbee write callbacks, or ESP-NOW RX callbacks to http\_ctrl\_task.

## **5\. Protocol Specifications & Data Contracts**

### **5.1 ELVCCI-015 (Midea CCM-15) HTTP XML Protocol**

Derived from HomeOps/py-ccm15 (PROTOCOL.md):

* **Read Endpoint:** GET http\://\<ELVCCI\_IP\>/status.xml (supports optional password auth on firmwares that require it).  
* **Payload Format:** Flat XML containing \<p00\> through \<p63\>, each holding a 16-character hex string (8 bytes). All zeros (0000000000000000) indicates an unconfigured slot.  
* **Byte Layout (bytes\[0..7\]):**  
  * bytes\[0\]: Bit 0 \= Power (1=ON, 0=OFF); Bits 1–7 \= error/reserved flags.  
  * bytes\[1\]: Lower nibble (& 0x0F) \= Mode (0=Cool, 1=Heat, 2=Dry, 3=Fan, 4=Auto); Upper nibble (\>\> 4\) \= Fan (0=Auto, 1=Low, 2=Med, 3=High).  
  * bytes\[2\]: Ambient (room) temperature in °C (unsigned integer).  
  * bytes\[3\]: Target setpoint temperature in °C (unsigned integer).  
  * bytes\[4\]: Bit 0 \= Aux Heater, Bit 1 \= Swing.  
  * bytes\[5..7\]: Reserved.  
* **Write Endpoint:** GET http\://\<ELVCCI\_IP\>/ctrl.xml?id=\<XX\>\&p=\<0\|1\>\&t=\<17..30\>\&m=\<mode\>\&f=\<fan\>.  
* **Critical Implementation Gotcha:** As documented in py-ccm15 Issue \#15, status mode codes returned by /status.xml can differ from command mode codes expected by /ctrl.xml (causing Heat mode to revert to Cool on temperature changes if reused blindly). The C driver **must** maintain two explicit lookup tables: ccm15\_status\_to\_internal\_mode() and internal\_to\_ccm15\_ctrl\_mode(), and validate both against the live ELVCCI-015 unit during Phase 2\.

### **5.2 Zigbee 3.0 ZCL Cluster Mapping**

Expose **Endpoint 1** (ESP\_ZB\_AF\_HA\_PROFILE\_ID, ESP\_ZB\_HA\_THERMOSTAT\_DEVICE\_ID) with:

* **Thermostat Cluster (0x0201):**  
  * LocalTemperature (0x0000, int16\_t): room\_temp \* 100 (e.g., 24°C → 2400).  
  * OccupiedCoolingSetpoint (0x0011, int16\_t): target\_temp \* 100\.  
  * OccupiedHeatingSetpoint (0x0012, int16\_t): target\_temp \* 100\.  
  * SystemMode (0x001C, uint8\_t): 0x00=Off, 0x01=Auto, 0x03=Cool, 0x04=Heat, 0x07=Fan Only, 0x08=Dry.  
* **Fan Control Cluster (0x0202):**  
  * FanMode (0x0000, uint8\_t): 0x01=Low, 0x02=Med, 0x03=High, 0x05=Auto.

### **5.3 ESP-NOW Binary Contract**

C  
typedef struct \_\_attribute\_\_((packed)) {  
    uint8\_t  magic;        // 0xA5  
    uint8\_t  msg\_type;     // 0x01 \= STATE\_BROADCAST, 0x02 \= CMD\_REQUEST  
    uint8\_t  ac\_index;     // 0..63  
    uint8\_t  power;        // 0 or 1  
    uint8\_t  mode;         // internal\_mode\_t  
    uint8\_t  fan;          // internal\_fan\_t  
    uint8\_t  room\_temp;    // Celsius  
    uint8\_t  target\_temp;  // Celsius  
    uint16\_t crc16;        // Integrity check  
} vrf\_espnow\_packet\_t;

## **6\. Required sdkconfig.defaults**

Ini, TOML  
\# Target & Flash  
CONFIG\_IDF\_TARGET\="esp32c6"  
CONFIG\_ESPTOOLPY\_FLASHSIZE\_16MB\=y

\# Radio Coexistence (Mandatory for Wi-Fi \+ Zigbee on single antenna)  
CONFIG\_ESP\_COEX\_SW\_COEXIST\_ENABLE\=y  
CONFIG\_IEEE802154\_ENABLED\=y  
CONFIG\_ZB\_ENABLED\=y  
CONFIG\_ZB\_ZED\=y

\# Wi-Fi SRAM Optimization  
CONFIG\_ESP\_WIFI\_DYNAMIC\_TX\_BUFFER\=y  
CONFIG\_ESP\_WIFI\_DYNAMIC\_TX\_BUFFER\_NUM\=32  
CONFIG\_ESP\_WIFI\_DYNAMIC\_RX\_BUFFER\_NUM\=32

\# Libc & FreeRTOS Profiling  
CONFIG\_NEWLIB\_NANO\_FORMAT\=y  
CONFIG\_FREERTOS\_USE\_TRACE\_FACILITY\=y  
CONFIG\_FREERTOS\_GENERATE\_RUN\_TIME\_STATS\=y

## **7\. Repository Structure**

Plaintext  
vrf-c6-panel/  
├── CMakeLists.txt  
├── sdkconfig.defaults  
├── partitions.csv                \# Custom partition table (factory app \+ ZB NVS)  
├── components/  
│   ├── waveshare\_bsp/            \# Imported from Waveshare 09\_LVGL\_V9\_Test  
│   ├── ccm15\_client/             \# HTTP GET/POST, XML tag extractor, hex bitmasking  
│   ├── zb\_thermostat/            \# ZBOSS ZED init, Cluster 0x0201/0x0202, action handler  
│   ├── espnow\_sync/              \# Master broadcast & Node command forwarding  
│   └── ui\_thermostat/            \# LVGL v9 screens, partial buffer setup, event callbacks  
└── main/  
    ├── main.c                    \# App boot, mutex/queue creation, task spawning  
    ├── app\_state.h               \# Shared state structs & thread-safe accessors  
    └── Kconfig.projbuild         \# Menuconfig options: Wi-Fi creds, ELVCCI IP, Master/Node role, AC index

## **8\. Phased Agentic Implementation Plan & Verification Gates**

Feed this document into your agentic IDE (Claude Code / Codex / Cursor) and execute one phase at a time. Do not advance to the next phase until the verification gate passes.

### **Phase 1: BSP, LVGL v9 Partial Buffer & Memory Baseline**

* **Agent Task:** Scaffold vrf-c6-panel from Waveshare's 09\_LVGL\_V9\_Test. Implement ui\_thermostat with a 1/10th partial draw buffer (480 × 48 × 2), xGuiSemaphore, and a minimal thermostat screen (Room Temp, Target Temp, Mode badge, \+/- and Power buttons).  
* **Verification Gate:** idf.py build flash monitor. Confirm touch responsiveness at ≥30 FPS and log esp\_get\_free\_heap\_size() \> 200,000 bytes before enabling radios.

### **Phase 2: ccm15\_client HTTP XML Parser & Mock Verification**

* **Agent Task:** Implement ccm15\_client with static XML response buffers, hex-to-byte decoding, separate status/command mode lookup tables, and http\_poll\_task \+ http\_ctrl\_task consuming xCmdQueue.  
* **Verification Gate:** Run a local Python mock server serving a captured status.xml from your ELVCCI-015 (and then test against the live ELVCCI-015). Verify Heat/Cool mode transitions do not revert on setpoint changes, and confirm zero heap leak over 100 consecutive polls.

### **Phase 3: Zigbee 3.0 ZED & Wi-Fi Coexistence**

* **Agent Task:** Apply sdkconfig.defaults, implement zb\_thermostat as a ZED exposing Clusters 0x0201 and 0x0202, and wire bidirectional sync: http\_poll\_task → esp\_zb\_zcl\_set\_attribute\_val(), and zb\_action\_handler → xCmdQueue.  
* **Verification Gate:** Pair the ESP32-C6 to your existing Zigbee hub. Toggle the AC from a physical Zigbee wall switch, Apple HomeKit, and the local AMOLED screen. Confirm all three stay synchronized within 10 seconds with zero Zigbee network drops over a 24-hour soak test.

### **Phase 4: Stack & Heap Hardening**

* **Agent Task:** Instrument all tasks with uxTaskGetStackHighWaterMark(NULL) and heap\_caps\_get\_minimum\_free\_size(MALLOC\_CAP\_INTERNAL). Trim over-allocated task stacks to used \+ 512 bytes.  
* **Verification Gate:** Minimum free internal heap remains \> 50 KB under simultaneous touch interaction, HTTP polling, and Zigbee attribute reporting.

### **Phase 5: ESP-NOW Master/Node Scaling (Optional)**

* **Agent Task:** Implement espnow\_sync using vrf\_espnow\_packet\_t with CRC16 validation. Gate http\_poll\_task behind CONFIG\_VRF\_ROLE\_MASTER.  
* **Verification Gate:** Flash one Master and one Node panel. Confirm sub-50ms screen sync on the Node when Master polls, and verify tapping \+ on the Node updates the ELVCCI-015 via the Master without the Node ever issuing an HTTP request.

## **9\. Future Extension Hooks**

* **Native Wi-Fi HomeKit (HAP) / Matter:** Because app\_state.h and xCmdQueue decouple the transport layer from ccm15\_client and ui\_thermostat, zb\_thermostat can be swapped out for esp-apple-homekit-adk (HAP over Wi-Fi) or esp-matter without modifying the HTTP or LVGL components.  
* **Local Voice Control:** The onboard ES8311 codec and ES7210 dual-mic ADC remain unallocated in Phases 1–5 and can be wired in a future phase to stream wake-word-triggered audio to a local Whisper/SLM endpoint.
