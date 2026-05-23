#include <Arduino.h>
#include <driver/twai.h>
#include <WiFi.h>
#include <WebServer.h>

// ─── CONFIG ───────────────────────────────────────────────
const char* WIFI_SSID     = ""; //Wifi network and password here
const char* WIFI_PASSWORD = ""; 
// ──────────────────────────────────────────────────────────

#define CAN_TX_PIN GPIO_NUM_5
#define CAN_RX_PIN GPIO_NUM_35

#define NUM_CELLS       24

// ─── VOLTAGE ──────────────────────────────────────────────
//
#define VOL_CELLS_PER_MSG   4
#define VOL_NUM_GROUPS      6    // 24 cells / 4 per message
#define VOL_ID_MASK     0x1FFFFF00
#define VOL_ID_START    0x00000000
#define VOL_ID_END      0x18000000 //I had to strip these because of my agreement with the company, but the idea is that I decoded the range and set it here
#define VOL_ID_STEP     0x00010000

// ─── TEMPERATURE ──────────────────────────────────────────
#define TEMP_CELLS_PER_MSG   4
#define TEMP_NUM_GROUPS      6
#define TEMP_ID_MASK     0x1FFFFF00
#define TEMP_ID_START    0x18000000
#define TEMP_ID_END      0x18000000   //Again I needed to strip this information for all the same reasons, but I decoded the range and set it here
#define TEMP_ID_STEP     0x00010000

// ─── RESISTANCE ───────────────────────────────────────────
#define RES_CELLS_PER_MSG   0
#define RES_NUM_GROUPS      0    // 24 cells / 4 per message
#define RES_ID_MASK     0x1FFFFF00
#define RES_ID_START    0x00000000
#define RES_ID_END      0x00000000
#define RES_ID_STEP     0x00010000

// ─── STATE OF CHARGE ──────────────────────────────────────
#define SOC_ID_MASK     0x1FFFFF00
#define SOC_ID_START    0x00000000   // placeholder
#define SOC_ID_END      0x00000000   // placeholder
#define SOC_ID_STEP     0x00010000

// ─── STATE OF HEALTH ──────────────────────────────────────
#define SOH_ID_MASK     0x1FFFFF00
#define SOH_ID_START    0x00000000   // placeholder
#define SOH_ID_END      0x00000000   // placeholder
#define SOH_ID_STEP     0x00010000

// ─── PACK VOLTAGE ─────────────────────────────────────────
// Calculated as the sum of all 24 cell voltages — updated live on every
// voltage frame received. No CAN ID needed.

// ─── DATA STORAGE ─────────────────────────────────────────
double cellVol[NUM_CELLS];
double cellTemp[NUM_CELLS];
double cellRes[NUM_CELLS];
double cellSoc[NUM_CELLS];
double cellSoh[NUM_CELLS];
double packVol = 0.0;

bool volReceived  = false;
bool tempReceived = false;
bool resReceived  = false;
bool socReceived  = false;
bool sohReceived  = false;

WebServer server(80);

// ─── HELPERS ──────────────────────────────────────────────

// Decode 4 x 16-bit big-endian values from an 8-byte CAN frame, scale by factor
// Writes into dest[] starting at offset
void decodeCells(const twai_message_t& msg, double* dest, int offset, double scale) {
  for (int i = 0; i < msg.data_length_code && (i / 2) < VOL_CELLS_PER_MSG; i += 2) {
    dest[offset + (i / 2)] = ((msg.data[i] << 8) | msg.data[i + 1]) * scale;
  }
}

// Recalculates pack voltage as the sum of all cell voltages.
// Called every time any cell voltage is updated.
void recalcPackVol() {
  double sum = 0.0;
  for (int i = 0; i < NUM_CELLS; i++) sum += cellVol[i];
  packVol = sum;
}

// Returns group index (0-5) if masked ID is in range, else -1
int getGroup(uint32_t id, uint32_t mask, uint32_t start, uint32_t end, uint32_t step) {
  if (start == 0 && end == 0) return -1;  // placeholder not configured yet
  uint32_t masked = id & mask;
  if (masked < start || masked > end) return -1;
  return (int)((masked - start) / step);
}

// ─── HTML PAGE ────────────────────────────────────────────
/*
Fully written by claude, this function serves a complete HTML page with embedded CSS and JavaScript.
*/
void handleRoot() {
  // Language: C++ raw string served as HTML to browser
  String html = R"rawhtml(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>BMU Monitor</title>
  <link rel="preconnect" href="https://fonts.googleapis.com">
  <link href="https://fonts.googleapis.com/css2?family=Share+Tech+Mono&family=Barlow+Condensed:wght@300;500;700&display=swap" rel="stylesheet">
  <style>
    :root {
      --bg:       #0a0c0e;
      --panel:    #111418;
      --border:   #1e2530;
      --accent:   #00e5ff;
      --good:     #39ff14;
      --warn:     #ffb800;
      --danger:   #ff2d2d;
      --muted:    #3a4555;
      --text:     #c8d8e8;
      --head:     #ffffff;
    }
    * { box-sizing: border-box; margin: 0; padding: 0; }

    body {
      background: var(--bg);
      color: var(--text);
      font-family: 'Barlow Condensed', sans-serif;
      font-size: 15px;
      min-height: 100vh;
      padding: 20px;
    }

    /* Scan-line overlay */
    body::before {
      content: '';
      position: fixed; inset: 0;
      background: repeating-linear-gradient(
        0deg, transparent, transparent 2px,
        rgba(0,0,0,0.07) 2px, rgba(0,0,0,0.07) 4px
      );
      pointer-events: none;
      z-index: 999;
    }

    header {
      display: flex;
      align-items: baseline;
      gap: 20px;
      border-bottom: 1px solid var(--border);
      padding-bottom: 14px;
      margin-bottom: 20px;
    }
    header h1 {
      font-family: 'Share Tech Mono', monospace;
      font-size: 1.5rem;
      color: var(--accent);
      letter-spacing: 0.12em;
      text-transform: uppercase;
    }
    header .subtitle {
      color: var(--muted);
      font-size: 0.85rem;
      letter-spacing: 0.08em;
      text-transform: uppercase;
    }
    .status-bar {
      margin-left: auto;
      display: flex;
      align-items: center;
      gap: 8px;
      font-family: 'Share Tech Mono', monospace;
      font-size: 0.8rem;
    }
    .dot {
      width: 8px; height: 8px;
      border-radius: 50%;
      background: var(--muted);
      transition: background 0.3s;
    }
    .dot.live { background: var(--good); box-shadow: 0 0 6px var(--good); animation: pulse 1.5s infinite; }
    @keyframes pulse { 0%,100%{opacity:1} 50%{opacity:0.4} }

    /* Pack voltage banner */
    .pack-banner {
      background: var(--panel);
      border: 1px solid var(--border);
      border-left: 3px solid var(--accent);
      padding: 12px 20px;
      margin-bottom: 20px;
      display: flex;
      align-items: center;
      gap: 24px;
    }
    .pack-label {
      font-family: 'Share Tech Mono', monospace;
      font-size: 0.75rem;
      color: var(--muted);
      letter-spacing: 0.1em;
      text-transform: uppercase;
    }
    .pack-value {
      font-family: 'Share Tech Mono', monospace;
      font-size: 2rem;
      color: var(--accent);
      letter-spacing: 0.05em;
    }
    .pack-unit {
      font-size: 0.9rem;
      color: var(--muted);
    }
    .no-data {
      color: var(--muted);
      font-style: normal;
    }

    /* Main table wrapper */
    .table-wrapper {
      overflow-x: auto;
    }
    table {
      width: 100%;
      border-collapse: collapse;
      min-width: 640px;
    }
    thead tr {
      background: var(--panel);
    }
    thead th {
      font-family: 'Share Tech Mono', monospace;
      font-size: 0.75rem;
      letter-spacing: 0.15em;
      text-transform: uppercase;
      color: var(--accent);
      padding: 10px 14px;
      border: 1px solid var(--border);
      text-align: center;
      white-space: nowrap;
    }
    thead th:first-child {
      color: var(--muted);
      width: 60px;
    }
    tbody tr {
      transition: background 0.15s;
    }
    tbody tr:hover {
      background: rgba(0, 229, 255, 0.04);
    }
    tbody tr:nth-child(4n+1),
    tbody tr:nth-child(4n+2),
    tbody tr:nth-child(4n+3),
    tbody tr:nth-child(4n+4) {
      border-top: 1px solid transparent;
    }
    /* Group separator every 4 rows */
    tbody tr:nth-child(4n+1) td {
      border-top: 1px solid var(--border);
    }
    td {
      padding: 7px 14px;
      border-right: 1px solid var(--border);
      border-left: 1px solid var(--border);
      text-align: center;
      font-family: 'Share Tech Mono', monospace;
      font-size: 0.9rem;
    }
    td:first-child {
      color: var(--muted);
      font-size: 0.75rem;
      letter-spacing: 0.08em;
      background: var(--panel);
    }
    .val-good   { color: var(--good); }
    .val-warn   { color: var(--warn); }
    .val-danger { color: var(--danger); }
    .val-none   { color: var(--muted); }

    footer {
      margin-top: 18px;
      font-family: 'Share Tech Mono', monospace;
      font-size: 0.72rem;
      color: var(--muted);
      letter-spacing: 0.08em;
    }
  </style>
</head>
<body>
  <header>
    <h1>BMU-L3724 ▸ CELL MONITOR</h1>
    <span class="subtitle">Kgooer / ESP32-EVB</span>
    <div class="status-bar">
      <div class="dot" id="liveDot"></div>
      <span id="liveLabel">CONNECTING</span>
    </div>
  </header>

  <!-- Pack Voltage Banner -->
  <div class="pack-banner">
    <div>
      <div class="pack-label">Pack Voltage</div>
      <div class="pack-value" id="packVal"><span class="no-data">— —</span></div>
    </div>
    <div class="pack-unit">V</div>
  </div>

  <!-- Cell Table -->
  <div class="table-wrapper">
    <table>
      <thead>
        <tr>
          <th>#</th>
          <th>VOL (V)</th>
          <th>TEMP (°C)</th>
          <th>RES (Ω)</th>
          <th>SOC (%)</th>
          <th>SOH (%)</th>
        </tr>
      </thead>
      <tbody id="cellTable"></tbody>
    </table>
  </div>

  <footer id="ts">Waiting for first frame...</footer>

  <script>
    const NUM_CELLS = 24;

    // Classify a value for coloring. Pass null ranges to always show neutral.
    function classify(v, goodLo, goodHi, warnLo, warnHi) {
      if (v === null || v === 0) return 'val-none';
      if (v >= goodLo && v <= goodHi) return 'val-good';
      if (v >= warnLo && v <= warnHi) return 'val-warn';
      return 'val-danger';
    }

    function fmtVol(v)  { return v ? v.toFixed(3) : '-.---'; }
    function fmtTemp(v) { return v ? v.toFixed(1)  : '--.-'; }
    function fmtRes(v)  { return v ? v.toFixed(3) : '--.--'; }  // Displays exactly 3 decimals
    function fmtPct(v)  { return v ? v.toFixed(1)  : '--.-'; }

    // Build table skeleton on load
    (function buildTable() {
      const tbody = document.getElementById('cellTable');
      for (let i = 1; i <= NUM_CELLS; i++) {
        const tr = document.createElement('tr');
        tr.id = `row${i}`;
        tr.innerHTML =
          `<td>CELL ${String(i).padStart(2,'0')}</td>` +
          `<td id="vol${i}"  class="val-none">-.---</td>` +
          `<td id="temp${i}" class="val-none">--.-</td>` +
          `<td id="res${i}"  class="val-none">--.--</td>` +
          `<td id="soc${i}"  class="val-none">--.-</td>` +
          `<td id="soh${i}"  class="val-none">--.-</td>`;
        tbody.appendChild(tr);
      }
    })();

    let frameCount = 0;

    async function refresh() {
      try {
        const r = await fetch('/data');
        const d = await r.json();

        // Pack voltage
        const pv = document.getElementById('packVal');
        if (d.packVol > 0) {
          pv.textContent = d.packVol.toFixed(2);
          pv.className = '';
        } else {
          pv.innerHTML = '<span class="no-data">— —</span>';
        }

        // Per-cell columns
        for (let i = 1; i <= NUM_CELLS; i++) {
          const v = d.vol[i-1], t = d.temp[i-1],
                rs = d.res[i-1], sc = d.soc[i-1], sh = d.soh[i-1];

          const volEl = document.getElementById(`vol${i}`);
          volEl.textContent = fmtVol(v);
          volEl.className = classify(v, 2.8, 4.2, 2.5, 4.25);

          const tEl = document.getElementById(`temp${i}`);
          tEl.textContent = fmtTemp(t);
          tEl.className = classify(t, 0, 45, -10, 55);

          const rEl = document.getElementById(`res${i}`);
          rEl.textContent = fmtRes(rs);
          rEl.className = rs ? 'val-good' : 'val-none';

          const scEl = document.getElementById(`soc${i}`);
          scEl.textContent = fmtPct(sc);
          scEl.className = classify(sc, 20, 100, 10, 20);

          const shEl = document.getElementById(`soh${i}`);
          shEl.textContent = fmtPct(sh);
          shEl.className = classify(sh, 80, 100, 60, 80);
        }

        frameCount++;
        const dot = document.getElementById('liveDot');
        dot.className = 'dot live';
        document.getElementById('liveLabel').textContent = 'LIVE';
        document.getElementById('ts').textContent =
          `Last update: ${new Date().toLocaleTimeString()}  |  Frames: ${frameCount}`;

      } catch(e) {
        document.getElementById('liveDot').className = 'dot';
        document.getElementById('liveLabel').textContent = 'DISCONNECTED';
      }
    }

    setInterval(refresh, 1000);
    refresh();
  </script>
</body>
</html>
)rawhtml";
  server.send(200, "text/html", html);
}

// ─── JSON DATA ENDPOINT ───────────────────────────────────
//Returns all cell arrays + pack voltage
void handleData() {
  //Build arrays
  char buf[2048];
  int pos = 0;

  auto app = [&](const char* s) {
    while (*s && pos < (int)sizeof(buf)-1) buf[pos++] = *s++;
  };

  auto appF = [&](double v, int dec) {
    char tmp[16];
    if (dec == 4) sprintf(tmp, "%.4f", v);     //Added support for 4 decimals
    else if (dec == 3) sprintf(tmp, "%.3f", v);
    else if (dec == 2) sprintf(tmp, "%.2f", v);
    else sprintf(tmp, "%.1f", v);
    app(tmp);
  };

  app("{");

  // Helper lambda to append a named double array (Now accepts 'dec')
  auto appendArr = [&](const char* key, double* arr, int len, int dec) {
    app("\""); app(key); app("\":[");
    for (int i = 0; i < len; i++) {
      appF(arr[i], dec); //Uses the passed decimal count instead of forcing 3
      if (i < len-1) app(",");
    }
    app("]");
  };

  // Now we can specify exactly how much precision each array gets sent with
  appendArr("vol",  cellVol,  NUM_CELLS, 3); app(",");
  appendArr("temp", cellTemp, NUM_CELLS, 1); app(",");
  appendArr("res",  cellRes,  NUM_CELLS, 4); app(","); //4 decimals for accurate Ohms!
  appendArr("soc",  cellSoc,  NUM_CELLS, 1); app(",");
  appendArr("soh",  cellSoh,  NUM_CELLS, 1); app(",");
  app("\"packVol\":"); appF(packVol, 2);
  app("}");

  buf[pos] = '\0';
  server.send(200, "application/json", buf);
}

// ─── SETUP ────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(1000);

  // Zero out all cell arrays
  memset(cellVol,  0, sizeof(cellVol));
  memset(cellTemp, 0, sizeof(cellTemp));
  memset(cellRes,  0, sizeof(cellRes));
  memset(cellSoc,  0, sizeof(cellSoc));
  memset(cellSoh,  0, sizeof(cellSoh));

  Serial.println("=== ESP32-EVB BMU Monitor ===");

  // WiFi
  Serial.printf("[WiFi] Connecting to %s", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.printf("\n[WiFi]  http://%s\n", WiFi.localIP().toString().c_str());

  // HTTP routes
  server.on("/",     handleRoot);
  server.on("/data", handleData);
  server.begin();
  Serial.println("[HTTP] Server started");

  // CAN
  twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
      CAN_TX_PIN, CAN_RX_PIN, TWAI_MODE_LISTEN_ONLY);
  twai_timing_config_t  t_config = TWAI_TIMING_CONFIG_250KBITS();
  twai_filter_config_t  f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  if (twai_driver_install(&g_config, &t_config, &f_config) != ESP_OK) {
    Serial.println("[CAN] Driver install failed"); return;
  }
  if (twai_start() != ESP_OK) {
    Serial.println("[CAN] Failed to start"); return;
  }
  Serial.println("[CAN] Listening at 250 kbps");
}

// ─── LOOP ─────────────────────────────────────────────────
void loop() {
  server.handleClient();

  twai_message_t msg;
  if (twai_receive(&msg, pdMS_TO_TICKS(10)) != ESP_OK) return;
  if (!msg.extd) return;  // only 29-bit extended frames

  uint32_t id = msg.identifier;
  int group = -1;

  // ── VOLTAGE ──────────────────────────────────────────────
  group = -1;
  if (VOL_ID_START != 0) {
    uint32_t m = id & VOL_ID_MASK;
    if (m >= VOL_ID_START && m <= VOL_ID_END)
      group = (m - VOL_ID_START) / VOL_ID_STEP;
  }
  if (group >= 0 && group < VOL_NUM_GROUPS) {
    int offset = group * VOL_CELLS_PER_MSG;
    for (int i = 0; i + 1 < msg.data_length_code; i += 2)
      cellVol[offset + i/2] = ((msg.data[i] << 8) | msg.data[i+1]) * 0.001;
    recalcPackVol();  // sum all 24 cells -> packVol
    Serial.printf("[VOL ] 0x%08X → cells %02d-%02d  |  Pack: %.3f V\n",
                  id, offset+1, offset+VOL_CELLS_PER_MSG, packVol);
  }

  // ── TEMPERATURE ──────────────────────────────────────────
  group = -1;
  if (TEMP_ID_START != 0) {
    uint32_t m = id & TEMP_ID_MASK;
    if (m >= TEMP_ID_START && m <= TEMP_ID_END)
      group = (m - TEMP_ID_START) / TEMP_ID_STEP;
  }
  if (group >= 0 && group < TEMP_NUM_GROUPS) {
    int offset = group * TEMP_CELLS_PER_MSG;
    
    for (int i = 0; i + 1 < msg.data_length_code; i += 2) {
      uint16_t raw_hex = (msg.data[i] << 8) | msg.data[i + 1]; // Big endian concantenation
      float temp_raw = ((int32_t)raw_hex - 810) / 10.0f;   // offset=810, scale=10
      temp_raw += 1.0f; // Adjust for observed ~1°C discrepancy (calibration)
      cellTemp[offset + (i / 2)] = roundf(temp_raw * 2.0f) / 2.0f;  // round to nearest 0.5
    }
    
    Serial.printf("[TEMP] 0x%08X → cells %02d-%02d\n",
                  id, offset + 1, offset + TEMP_CELLS_PER_MSG);
  }

  // ── RESISTANCE ───────────────────────────────────────────
  /*group = -1;
  if (RES_ID_START != 0) {
    uint32_t m = id & RES_ID_MASK;
    if (m >= RES_ID_START && m <= RES_ID_END)
      group = (m - RES_ID_START) / RES_ID_STEP;
  }
  if (group >= 0 && group < RES_NUM_GROUPS) {
    int offset = group * RES_CELLS_PER_MSG;
    for (int i = 0; i + 1 < msg.data_length_code; i += 2)
      cellRes[offset + i/2] = ((msg.data[i] << 8) | msg.data[i+1]) / 5000.0;  // → Ohms
    Serial.printf("[RES ] 0x%08X → cells %02d-%02d\n",
                  id, offset+1, offset+RES_CELLS_PER_MSG);
  }
  */

  // ── STATE OF CHARGE ──────────────────────────────────────
  // TODO: uncomment and set scaling factor once IDs are known
  /*
  group = -1;
  if (SOC_ID_START != 0) {
    uint32_t m = id & SOC_ID_MASK;
    if (m >= SOC_ID_START && m <= SOC_ID_END)
      group = (m - SOC_ID_START) / SOC_ID_STEP;
  }
  if (group >= 0 && group < NUM_GROUPS) {
    int offset = group * CELLS_PER_MSG;
    for (int i = 0; i + 1 < msg.data_length_code; i += 2)
      cellSoc[offset + i/2] = ((msg.data[i] << 8) | msg.data[i+1]) * 0.1; // adjust scale
    Serial.printf("[SOC ] 0x%08X → cells %02d-%02d\n",
                  id, offset+1, offset+CELLS_PER_MSG);
  }
  */

  // ── STATE OF HEALTH ──────────────────────────────────────
  // TODO: uncomment and set scaling factor once IDs are known
  /*
  group = -1;
  if (SOH_ID_START != 0) {
    uint32_t m = id & SOH_ID_MASK;
    if (m >= SOH_ID_START && m <= SOH_ID_END)
      group = (m - SOH_ID_START) / SOH_ID_STEP;
  }
  if (group >= 0 && group < NUM_GROUPS) {
    int offset = group * CELLS_PER_MSG;
    for (int i = 0; i + 1 < msg.data_length_code; i += 2)
      cellSoh[offset + i/2] = ((msg.data[i] << 8) | msg.data[i+1]) * 0.1; // adjust scale
    Serial.printf("[SOH ] 0x%08X → cells %02d-%02d\n",
                  id, offset+1, offset+CELLS_PER_MSG);
  }
  */
}