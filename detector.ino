/*
 * ============================================================
 *  DETECTOR DE DISPOSITIVOS ELECTRÓNICOS - ESP32
 *  Sistema para concursos de admisión
 * ------------------------------------------------------------
 *  Detecta: WiFi (modo promiscuo), Bluetooth (BT scan),
 *           campo EMF analógico (pin GPIO34)
 *  Envía datos JSON al servidor Ubuntu en puerto 3002
 * ============================================================
 *
 *  LIBRERÍAS REQUERIDAS (Gestor de librerías Arduino IDE):
 *    - ArduinoJson  por bblanchon  (v6.x)
 *    - "esp32" board package por Espressif
 *
 *  INSTALACIÓN ESP32 EN ARDUINO IDE:
 *    Archivo > Preferencias > URLs adicionales:
 *    https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
 *    Luego: Herramientas > Placa > Gestor de placas > "esp32" > Instalar
 * ============================================================
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "esp_wifi.h"
#include "esp_bt.h"
#include "esp_gap_bt_api.h"
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>

// ============================================================
//  CONFIGURACIÓN — EDITA ESTOS VALORES
// ============================================================
const char* WIFI_SSID     = "Polaris";        // Red WiFi del aula
const char* WIFI_PASSWORD = "cosmos2004";

// IP pública o privada de tu instancia Ubuntu AWS
// Si el ESP32 está en la misma red local usa IP privada
const char* SERVER_URL    = "http://107.23.120.86:3002/api/deteccion";

const char* AULA_ID       = "AULA_01";            // Identificador del aula
const int   EMF_PIN       = 34;                    // Pin analógico sensor EMF
const int   LED_PIN       = 2;                     // LED interno ESP32
const int   UMBRAL_EMF    = 2000;                  // 0-4095, ajusta según ruido base
const int   INTERVALO_MS  = 3000;                  // Envío cada 3 segundos
// ============================================================

// --- Variables globales ---
int     wifiDevicesCount  = 0;
int     btDevicesCount    = 0;
int     emfValue          = 0;
bool    alertaActiva      = false;
String  ultimosMAC[20];           // Últimas MACs WiFi detectadas
int     macIndex          = 0;

// ============================================================
//  CALLBACK WIFI PROMISCUO
//  Se ejecuta cada vez que el ESP32 captura un paquete WiFi
// ============================================================
void IRAM_ATTR wifiSnifferCallback(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;   // Solo paquetes de gestión (beacons, probes)

  wifi_promiscuous_pkt_t* pkt = (wifi_promiscuous_pkt_t*)buf;
  uint8_t* payload = pkt->payload;

  // Extraer MAC de origen (bytes 10-15 del frame 802.11)
  char mac[18];
  snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
           payload[10], payload[11], payload[12],
           payload[13], payload[14], payload[15]);

  // Filtrar MACs de difusión y locales
  if (payload[10] == 0xFF) return;
  if (payload[10] & 0x02) return;  // MAC generada aleatoriamente (privacidad iOS/Android)

  // Verificar si ya registramos esta MAC
  String macStr = String(mac);
  for (int i = 0; i < macIndex && i < 20; i++) {
    if (ultimosMAC[i] == macStr) return;
  }

  ultimosMAC[macIndex % 20] = macStr;
  macIndex++;
  wifiDevicesCount++;
}

// ============================================================
//  ESCANEO BLUETOOTH CLÁSICO
// ============================================================
int escanearBluetooth() {
  int encontrados = 0;
  // El ESP32 puede detectar dispositivos BT en modo activo
  // Retorna RSSI de dispositivos visibles cercanos
  // Nota: BT clásico y BLE se detectan por separado
  
  // Escaneo BLE (Bluetooth Low Energy) — más común en auriculares
  BLEScan* pBLEScan = BLEDevice::getScan();
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(100);
  pBLEScan->setWindow(99);
  BLEScanResults* results = pBLEScan->start(2, false); // 2 segundos de escaneo
  encontrados = results->getCount();
  pBLEScan->clearResults();
  
  return encontrados;
}

// ============================================================
//  LEER SENSOR EMF ANALÓGICO
//  Conecta una bobina de cobre al pin GPIO34 (entrada ADC)
//  O usa un sensor TEMT6000 / módulo detector EMF
// ============================================================
int leerSensorEMF() {
  // Promedio de 10 lecturas para reducir ruido
  long suma = 0;
  for (int i = 0; i < 10; i++) {
    suma += analogRead(EMF_PIN);
    delay(5);
  }
  return suma / 10;
}

// ============================================================
//  ENVIAR DATOS AL SERVIDOR UBUNTU
// ============================================================
void enviarAlServidor() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[ERROR] Sin conexión WiFi");
    return;
  }

  // Construir JSON
  StaticJsonDocument<512> doc;
  doc["aula"]           = AULA_ID;
  doc["timestamp"]      = millis();
  doc["wifi_devices"]   = wifiDevicesCount;
  doc["bt_devices"]     = btDevicesCount;
  doc["emf_value"]      = emfValue;
  doc["emf_alerta"]     = (emfValue > UMBRAL_EMF);
  doc["alerta_activa"]  = alertaActiva;
  doc["rssi_ap"]        = WiFi.RSSI();

  // Agregar lista de MACs detectadas
  JsonArray macs = doc.createNestedArray("macs_detectadas");
  for (int i = 0; i < min(macIndex, 20); i++) {
    macs.add(ultimosMAC[i]);
  }

  String jsonStr;
  serializeJson(doc, jsonStr);

  // POST al servidor
  HTTPClient http;
  http.begin(SERVER_URL);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Aula-ID", AULA_ID);

  int httpCode = http.POST(jsonStr);

  if (httpCode == 200 || httpCode == 201) {
    Serial.printf("[OK] Enviado — WiFi:%d BT:%d EMF:%d\n",
                  wifiDevicesCount, btDevicesCount, emfValue);
    digitalWrite(LED_PIN, HIGH);
    delay(100);
    digitalWrite(LED_PIN, LOW);
  } else {
    Serial.printf("[ERROR] HTTP %d\n", httpCode);
  }

  http.end();

  // Reset contadores WiFi (se acumulan en el próximo ciclo)
  wifiDevicesCount = 0;
  macIndex = 0;
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  pinMode(EMF_PIN, INPUT);

  Serial.println("\n=== DETECTOR EMF - ESP32 ===");
  Serial.printf("Aula: %s\n", AULA_ID);

  // --- Conectar WiFi ---
  Serial.printf("Conectando a %s", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.printf("\nIP asignada: %s\n", WiFi.localIP().toString().c_str());

  // --- Activar modo promiscuo para captura WiFi ---
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_promiscuous_rx_cb(&wifiSnifferCallback);
  Serial.println("Modo promiscuo WiFi: ACTIVO");

  // --- Inicializar BLE ---
  BLEDevice::init("ESP32-Detector");
  Serial.println("BLE: ACTIVO");

  Serial.println("Sistema listo. Iniciando detección...\n");
}

// ============================================================
//  LOOP PRINCIPAL
// ============================================================
unsigned long ultimoEnvio = 0;

void loop() {
  // 1. Leer sensor EMF analógico
  emfValue = leerSensorEMF();

  // 2. Escanear Bluetooth cada ciclo
  btDevicesCount = escanearBluetooth();

  // 3. Evaluar alerta general
  alertaActiva = (wifiDevicesCount > 0) ||
                 (btDevicesCount > 0)   ||
                 (emfValue > UMBRAL_EMF);

  // 4. Log en Serial
  Serial.printf("WiFi: %2d | BT: %2d | EMF: %4d | Alerta: %s\n",
                wifiDevicesCount, btDevicesCount, emfValue,
                alertaActiva ? "⚠ SÍ" : "OK");

  // 5. Enviar al servidor cada INTERVALO_MS
  unsigned long ahora = millis();
  if (ahora - ultimoEnvio >= INTERVALO_MS) {
    enviarAlServidor();
    ultimoEnvio = ahora;
  }

  delay(500);
}

/*
 * ============================================================
 *  ESQUEMA DE CONEXIÓN HARDWARE (opcional - sensor EMF físico)
 * ============================================================
 *
 *  BOBINA CASERA (más económica):
 *    - 50-100 vueltas de hilo de cobre esmaltado en núcleo ferrita
 *    - Un extremo → GPIO34 (ADC1_CH6)
 *    - Otro extremo → GND
 *    - Resistencia 10kΩ entre GPIO34 y GND (pull-down)
 *
 *  AMPLIFICADOR LM358 (recomendado para mayor sensibilidad):
 *    Bobina → LM358 pin 3 (+)
 *    LM358 pin 2 (-) y pin 1 (out) conectados (buffer)
 *    LM358 pin 1 → GPIO34
 *    LM358 Vcc → 3.3V, GND → GND
 *
 *  LED indicador externo (opcional):
 *    GPIO2  → Resistencia 220Ω → LED → GND
 *
 *  IMPORTANTE: GPIO34, 35, 36, 39 son solo ENTRADA en ESP32
 *              No conectar salida de señal a estos pines
 * ============================================================
 */
