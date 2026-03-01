// This is the core C++ codes for LilyGo-A7670E ESP32 with LTE module
// This module pushes simulated sensor data to backend server
// To be used in conjunction with backend and frondend server
// that are currently hosted in Azure web hosting services.
// Together they function as end-to-end IoT deployment 
// without involvement of 3rd-party IoT platform
// Backend-repo: https://github.com/Dani-repo/iot-sensor2browser-backend
// Frontend-repo: https://github.com/Dani-repo/iot-sensor2browser-frontend
// MCU code (this) repo: https://github.com/Dani-repo/ESP32-LTE-IoT.git
// User access URL: https://iot-frontend-app.livelystone-836bb5fa.eastasia.azurecontainerapps.io/index.html


#include <Arduino.h>
#include <utilities.h>
#define TINY_GSM_MODEM_A7670
#include <TinyGsmClient.h>
#include <ArduinoHttpClient.h>
#include "..\dotenv.h"  

// -------------------------
// Board & modem selection
// -------------------------

// A7670 is AT‑compatible with SIM7600 in TinyGSM
#define TINY_GSM_MODEM_A7670

// T-A7670E pinout (from LilyGO docs / examples).
// If your factory example uses different pins,
// copy those values instead.
#define MODEM_TX 26       // ESP32 TX -> A7670 RX
#define MODEM_RX 27       // ESP32 RX -> A7670 TX
#define MODEM_PWRKEY 4    // Modem PWR pin
#define MODEM_POWER_ON 12 // Board power enable (sometimes called BOARD_POWERON)

#define SerialMon Serial
#define SerialAT Serial1

// -------------------------
// Backend config (Azure)
// -------------------------

const char BACKEND_HOST[] = "iot-backend-app.livelystone-836bb5fa.eastasia.azurecontainerapps.io";
const int BACKEND_PORT = 443; // <‑ use HTTPS
const char BACKEND_PATH[] = "/api/v1/mcu/readings";

// TODO: set to the same value as MCU_TOKEN in your backend Container App
//const char MCU_TOKEN[] = "YOUR_MCU_TOKEN_HERE";

// How often to send data (ms)
const unsigned long SEND_INTERVAL_MS = 60UL * 1000;

// -------------------------
// TinyGSM objects
// -------------------------

TinyGsm modem(SerialAT);

unsigned long lastSend = 0;

// -------------------------
// Helpers
// -------------------------

void powerOnModem()
{
    pinMode(MODEM_POWER_ON, OUTPUT);
    pinMode(MODEM_PWRKEY, OUTPUT);

    digitalWrite(MODEM_POWER_ON, HIGH);
    delay(100);

    // Typical power‑on sequence for A76xx
    digitalWrite(MODEM_PWRKEY, LOW);
    delay(500);
    digitalWrite(MODEM_PWRKEY, HIGH);
    delay(10000); // give modem time to boot
}

bool connectNetwork()
{
    auto simStatus = modem.getSimStatus();
    if (simStatus != SIM_READY)
    {
        SerialMon.print("[SIM] SIM NOT READY. Status=");
        SerialMon.println((int)simStatus);
        return false;
    }

    if (modem.isNetworkConnected())
    {
        SerialMon.println("[NET] Already connected");
    }
    else
    {
        SerialMon.println("[NET] Waiting for network registration...");
        if (!modem.waitForNetwork(120000L))
        {
            SerialMon.println("[NET] waitForNetwork() failed");
            return false;
        }

        if (!modem.isNetworkConnected())
        {
            SerialMon.println("[NET] Not registered after waitForNetwork()");
            return false;
        }

        SerialMon.print("[NET] Operator: ");
        SerialMon.println(modem.getOperator());
        SerialMon.print("[NET] Signal: ");
        SerialMon.println(modem.getSignalQuality());
    }

    SerialMon.print("[NET] Connecting to APN=");
    SerialMon.println(APN);

    if (!modem.isGprsConnected())
    {
        if (!modem.gprsConnect(APN, APN_USER, APN_PASS))
        {
            SerialMon.println("[NET] gprsConnect failed");
            return false;
        }
    }

    if (!modem.isGprsConnected())
    {
        SerialMon.println("[NET] GPRS not connected after gprsConnect()");
        return false;
    }

    SerialMon.println("[NET] GPRS connected, IP:");
    SerialMon.println(modem.localIP());
    return true;
}

String buildJsonPayload()
{
    static uint16_t postCounter = 0;

    String timestamp = "2026-02-28T12:00:00Z";

    int phase = postCounter / 10;      // 0,1,2
    int indexInPhase = postCounter % 10; // 0..9

    String json = "{";
    json += "\"readings\":[";

    if (phase == 0)
    {
        float temp = 10.0f * (indexInPhase + 1);  // 10,20,...,100

        json += "{";
        json += "\"sensor\":\"TEMP1\",";
        json += "\"value\":" + String(temp, 2) + ",";
        json += "\"timestamp\":\"" + timestamp + "\"";
        json += "}";
    }
    else if (phase == 1)
    {
        float pressure = 101.0f + indexInPhase;   // 101..110

        json += "{";
        json += "\"sensor\":\"Pressure1\",";
        json += "\"value\":" + String(pressure, 2) + ",";
        json += "\"timestamp\":\"" + timestamp + "\"";
        json += "}";
    }
    else
    {
        float temp = random(0, 401) / 10.0f;              // 0.0–40.0
        float pressure = 95.0f + random(0, 111) / 10.0f;  // 95.0–106.0

        json += "{";
        json += "\"sensor\":\"TEMP1\",";
        json += "\"value\":" + String(temp, 2) + ",";
        json += "\"timestamp\":\"" + timestamp + "\"";
        json += "}";

        json += ",";

        json += "{";
        json += "\"sensor\":\"Pressure1\",";
        json += "\"value\":" + String(pressure, 2) + ",";
        json += "\"timestamp\":\"" + timestamp + "\"";
        json += "}";
    }

    json += "]";
    json += "}";

    postCounter = (postCounter + 1) % 30;

    return json;
}

void sendReadings()
{
    if (!connectNetwork())
    {
        SerialMon.println("[HTTP] Cannot send, network not connected");
        return;
    }

    String payload = buildJsonPayload();
    SerialMon.println("[HTTPS] Payload:");
    SerialMon.println(payload);

    if (!modem.https_begin())
    {
        SerialMon.println("[HTTPS] https_begin failed");
        return;
    }

    String url = String("https://") + BACKEND_HOST + BACKEND_PATH;
    if (!modem.https_set_url(url))
    {
        SerialMon.println("[HTTPS] https_set_url failed");
        modem.https_end();
        return;
    }

    modem.https_set_content_type("application/json");
    modem.https_add_header("X-MCU-TOKEN", mcuToken);

    int statusCode = modem.https_post(payload);
    String response = modem.https_body();
    modem.https_end();

    SerialMon.print("[HTTPS] Status code: ");
    SerialMon.println(statusCode);
    SerialMon.print("[HTTPS] Response: ");
    SerialMon.println(response);

    if (statusCode != 200)
    {
        SerialMon.println("[HTTPS] Error posting readings");
    }
}

// -------------------------
// Arduino setup / loop
// -------------------------

void setup()
{
    SerialMon.begin(115200);
    delay(2000);
    
    randomSeed(micros());

    SerialMon.println();
    SerialMon.println("========================================");
    SerialMon.println("LILYGO T-A7670E LTE -> Azure backend");
    SerialMon.println("========================================");

    powerOnModem();

    SerialAT.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);
    delay(3000);

    SerialMon.println("[MODEM] Testing AT...");
    bool atOk = false;
    for (int i = 0; i < 5; i++)
    {
        if (modem.testAT())
        {
            atOk = true;
            break;
        }
        delay(1000);
    }
    SerialMon.println(atOk ? "[MODEM] AT OK" : "[MODEM] AT failed");

    SerialMon.println("[MODEM] Initializing modem...");
    bool initOk = modem.init();
    delay(500);
    SerialMon.println(initOk ? "[MODEM] Init OK" : "[MODEM] Init failed");

    String modemInfo = modem.getModemInfo();
    SerialMon.print("[MODEM] Info: ");
    SerialMon.println(modemInfo.length() ? modemInfo : "N/A");

    if (strlen(SIM_PIN) > 0)
    {
        SerialMon.println("[SIM] Unlocking SIM...");
        modem.simUnlock(SIM_PIN);
        delay(500);
    }

    auto simStatus = modem.getSimStatus();
    if (simStatus == SIM_READY)
    {
        SerialMon.println("[SIM] SIM READY");
    }
    else
    {
        SerialMon.print("[SIM] SIM NOT READY. Status=");

        if (!connectNetwork())
        {
            SerialMon.println("[MODEM] Initial network connect failed, will retry in loop");
        }

        // First send after short delay
        lastSend = millis() - SEND_INTERVAL_MS + 5000;
    }
}
void loop()
{
    unsigned long now = millis();
    if (now - lastSend >= SEND_INTERVAL_MS)
    {
        lastSend = now;
        SerialMon.println();
        SerialMon.println("------ Sending readings over LTE ------");
        sendReadings();
        SerialMon.println("------ Done ------");
    }

    delay(100);
}
