#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <esp_wifi.h>

// --- NAPT Configuration ---
// These are required for the NAT functionality
#if !defined(IP_NAPT_MAX)
#define IP_NAPT_MAX 1000
#endif

extern "C" {
  void ip_napt_init(uint16_t max_nat, uint8_t stats);
  void ip_napt_enable(uint32_t addr, int enable);
}

// --- Constants & Globals ---
const byte DNS_PORT = 53;
const int LED_PIN = 2; // Onboard LED usually

WebServer server(80);
DNSServer dnsServer;
Preferences preferences;

// Variables to hold configuration
String upstreamSSID = "";
String upstreamPass = "";
String repeaterSSID = "";
String repeaterPass = "";
bool hasConfig = false;

// Network IP configurations for AP mode
IPAddress apIP(192, 168, 4, 1);
IPAddress apNetMask(255, 255, 255, 0);

// --- HTML Content ---
// Kept simple for embedding. In a real app, might want to serve from SPIFFS/LittleFS.

const char* HEADER_HTML = R"(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width, initial-scale=1">
<style>
body{font-family:sans-serif;margin:0;padding:20px;background:#f0f2f5;color:#333}
.container{max-width:600px;margin:auto;background:#fff;padding:20px;border-radius:8px;box-shadow:0 2px 5px rgba(0,0,0,0.1)}
h2{margin-top:0;color:#007bff}
input,select{width:100%;padding:10px;margin:5px 0 15px;border:1px solid #ddd;border-radius:4px;box-sizing:border-box}
button{background:#007bff;color:#fff;border:none;padding:10px 15px;border-radius:4px;cursor:pointer;width:100%}
button:hover{background:#0056b3}
.card{background:#fafafa;padding:15px;margin-bottom:15px;border:1px solid #eee;border-radius:4px}
.status-ok{color:green} .status-err{color:red}
a{color:#007bff;text-decoration:none}
</style></head><body><div class="container">
)";

const char* FOOTER_HTML = "</div></body></html>";

// --- Helper Functions ---

String getClientsList() {
    wifi_sta_list_t wifi_sta_list;
    tcpip_adapter_sta_list_t adapter_sta_list;
    
    esp_wifi_ap_get_sta_list(&wifi_sta_list);
    tcpip_adapter_get_sta_list(&wifi_sta_list, &adapter_sta_list);
    
    String html = "<ul style='padding-left:20px'";
    if (wifi_sta_list.num == 0) {
        html += "<li>No devices connected</li>";
    } else {
        for (int i = 0; i < wifi_sta_list.num; i++) {
            tcpip_adapter_sta_info_t station = adapter_sta_list.sta[i];
            html += "<li>MAC: ";
            for(int j=0; j<6; j++){
                html += String(station.mac[j], HEX);
                if(j<5) html += ":";
            }
            // IP is 0.0.0.0 if not assigned yet by DHCP, but we can try showing it
            // html += " | IP: " + ip4addr_ntoa((const ip4_addr_t*)&station.ip);
            html += "</li>";
        }
    }
    html += "</ul>";
    return html;
}

void setupNAPT() {
    // Enable NAPT
    // We need to pass the IP of the SoftAP interface
    // Note: ip_napt_enable takes the IP in uint32_t little-endian usually, but Arduino IPAddress casts well.
    ip_napt_init(IP_NAPT_MAX, 1);
    ip_napt_enable(apIP, 1);
    Serial.println("NAPT Initialized");
}

// --- HTTP Handlers ---

void handleRoot() {
    String s = HEADER_HTML;
    s += "<h2>Status Dashboard</h2>";
    
    s += "<div class='card'>";
    s += "<strong>Uplink (WiFi):</strong> ";
    if (WiFi.status() == WL_CONNECTED) {
        s += "<span class='status-ok'>Connected to " + WiFi.SSID() + "</span><br>";
        s += "<strong>IP:</strong> " + WiFi.localIP().toString() + "<br>";
        s += "<strong>RSSI:</strong> " + String(WiFi.RSSI()) + " dBm";
    } else {
        s += "<span class='status-err'>Disconnected</span>";
    }
    s += "</div>";

    s += "<div class='card'>";
    s += "<strong>Repeater Info:</strong><br>";
    s += "<strong>SSID:</strong> " + WiFi.softAPSSID() + "<br>";
    s += "<strong>Clients:</strong> " + String(WiFi.softAPgetStationNum()) + "<br>";
    s += "</div>";

    s += "<div class='card'><strong>Connected Devices:</strong>";
    s += getClientsList();
    s += "</div>";

    s += "<button onclick=\"location.href='/config'\">Configure WiFi & Repeater</button>";
    s += FOOTER_HTML;
    server.send(200, "text/html", s);
}

void handleConfig() {
    String s = HEADER_HTML;
    s += "<h2>Configuration</h2>";
    s += "<form action='/save' method='POST'>";
    
    s += "<h3>Upstream WiFi (Connect to)</h3>";
    s += "<label>SSID</label><input type='text' name='ssid' value='" + upstreamSSID + "'>";
    s += "<label>Password</label><input type='password' name='pass' value='" + upstreamPass + "'>";
    
    s += "<h3>Repeater Settings</h3>";
    s += "<p><small>Leave blank to use default (UpstreamName_ext)</small></p>";
    s += "<label>Repeater Name</label><input type='text' name='rep_ssid' value='" + repeaterSSID + "'>";
    s += "<label>Repeater Password (min 8 chars)</label><input type='password' name='rep_pass' value='" + repeaterPass + "'>";

    s += "<button type='submit'>Save & Reboot</button>";
    s += "</form>";
    s += "<br><button onclick=\"location.href='/'\" style='background:#666'>Cancel</button>";
    s += FOOTER_HTML;
    server.send(200, "text/html", s);
}

void handleSave() {
    if (server.hasArg("ssid") && server.hasArg("pass")) {
        preferences.putString("ssid", server.arg("ssid"));
        preferences.putString("pass", server.arg("pass"));
        preferences.putString("rep_ssid", server.arg("rep_ssid"));
        preferences.putString("rep_pass", server.arg("rep_pass"));
        
        String s = HEADER_HTML;
        s += "<h2>Saved!</h2><p>Device is rebooting to apply settings...</p>";
        s += FOOTER_HTML;
        server.send(200, "text/html", s);
        delay(1000);
        ESP.restart();
    } else {
        server.send(400, "text/plain", "Missing arguments");
    }
}

void handleNotFound() {
    // If request is from the AP client and not for a known path, redirect to root (Captive Portal)
    // Only redirect if the host isn't our IP
    if (server.hostHeader() != apIP.toString()) {
        server.sendHeader("Location", String("http://") + apIP.toString(), true);
        server.send(302, "text/plain", "");
    } else {
        server.send(404, "text/plain", "Not Found");
    }
}

// --- Main Setup ---

void setup() {
    Serial.begin(115200);
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW); // LED ON usually means active

    preferences.begin("repeater", false);
    upstreamSSID = preferences.getString("ssid", "");
    upstreamPass = preferences.getString("pass", "");
    repeaterSSID = preferences.getString("rep_ssid", "");
    repeaterPass = preferences.getString("rep_pass", "");

    WiFi.mode(WIFI_AP_STA);
    
    // 1. Try to Connect to Upstream
    bool connected = false;
    if (upstreamSSID.length() > 0) {
        Serial.print("Connecting to: "); Serial.println(upstreamSSID);
        WiFi.begin(upstreamSSID.c_str(), upstreamPass.c_str());
        
        // Wait up to 15 seconds for connection
        int attempts = 0;
        while (WiFi.status() != WL_CONNECTED && attempts < 30) {
            delay(500);
            Serial.print(".");
            attempts++;
            digitalWrite(LED_PIN, !digitalRead(LED_PIN)); // Blink
        }
        
        if (WiFi.status() == WL_CONNECTED) {
            Serial.println("\nConnected! IP: " + WiFi.localIP().toString());
            connected = true;
            digitalWrite(LED_PIN, LOW); // Solid ON
        } else {
            Serial.println("\nFailed to connect.");
        }
    }

    // 2. Configure AP
    String finalRepeaterSSID;
    String finalRepeaterPass = repeaterPass;

    if (repeaterSSID.length() > 0) {
        finalRepeaterSSID = repeaterSSID;
    } else if (connected) {
        finalRepeaterSSID = upstreamSSID + "_ext";
    } else {
        finalRepeaterSSID = "ESP32_Repeater_Setup"; // Fallback if no upstream and no config
    }

    // Setup AP
    WiFi.softAPConfig(apIP, apIP, apNetMask);
    if (finalRepeaterPass.length() >= 8) {
        WiFi.softAP(finalRepeaterSSID.c_str(), finalRepeaterPass.c_str());
    } else {
        WiFi.softAP(finalRepeaterSSID.c_str()); // Open if no pass
    }

    Serial.print("AP Started: "); Serial.println(finalRepeaterSSID);
    Serial.print("AP IP: "); Serial.println(WiFi.softAPIP());

    // 3. Enable NAPT if connected
    if (connected) {
        setupNAPT();
    } else {
        // Start DNS Server for Captive Portal only if not fully functional (or always?)
        // Usually Captive Portal is best when setup is needed.
        // We will run it always to allow access to config via domain like "setup.com" or just intercepting
        dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
        dnsServer.start(DNS_PORT, "*", apIP);
    }

    // 4. Start Web Server
    server.on("/", handleRoot);
    server.on("/config", handleConfig);
    server.on("/save", HTTP_POST, handleSave);
    server.on("/generate_204", handleRoot);  // Android captive portal
    server.on("/fwlink", handleRoot);  // Microsoft captive portal
    server.onNotFound(handleNotFound);
    server.begin();
    Serial.println("HTTP Server Started");
}

void loop() {
    if (WiFi.status() != WL_CONNECTED && upstreamSSID.length() > 0) {
        // Retry logic could go here, or just blink LED
        digitalWrite(LED_PIN, HIGH); // Off
    }
    
    dnsServer.processNextRequest();
    server.handleClient();
}
