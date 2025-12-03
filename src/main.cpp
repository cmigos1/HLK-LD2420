#include <WiFi.h>
#include <PubSubClient.h>

const char* ssid = "S23";
const char* password = "Mqtt1234";
const char* mqtt_server = "10.240.11.104"; // troque para o IP do seu PC

// Pinos do HLK-LD2420 (UART)
// Conecte: LD2420 TX -> ESP32 GPIO16 
//          LD2420 RX -> ESP32 GPIO17 
//          LD2420 OUT -> ESP32 GPIO18 
#define RXD2 16
#define TXD2 17
#define SENSOR_OUT_PIN 18 

const int LED_PIN = 2; 

// Variáveis para o pino de estado
bool lastPresenceState = false;
unsigned long lastStatePublish = 0;
const unsigned long STATE_PUBLISH_INTERVAL = 500;  

// Variáveis para monitoramento de memória e reconexão WiFi
unsigned long lastMemCheck = 0;
const unsigned long MEM_CHECK_INTERVAL = 30000; 
unsigned long lastWifiCheck = 0;
const unsigned long WIFI_CHECK_INTERVAL = 10000; 

WiFiClient espClient;
PubSubClient client(espClient);

// Buffer para receber dados do sensor
char buffer[128];
int bufferIndex = 0;

// Última distância e tempo para evitar spam
int lastDistance = -1;
unsigned long lastPublish = 0;
const unsigned long PUBLISH_INTERVAL = 1000; // publica no máximo a cada 1s

void setup_wifi() {
  Serial.print("Conectando WiFi");
  WiFi.mode(WIFI_STA);  // Modo station (cliente)
  WiFi.setSleep(false); // Desabilita sleep do WiFi para melhor estabilidade
  WiFi.begin(ssid, password);
  
  int tentativas = 0;
  while (WiFi.status() != WL_CONNECTED && tentativas < 40) {
    delay(500);
    Serial.print(".");
    tentativas++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.print("WiFi conectado, IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nFalha ao conectar WiFi, reiniciando...");
    ESP.restart();
  }
}

// Verifica e reconecta WiFi se necessário
void checkWifiConnection() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi desconectado, reconectando...");
    WiFi.disconnect();
    WiFi.begin(ssid, password);
    
    int tentativas = 0;
    while (WiFi.status() != WL_CONNECTED && tentativas < 20) {
      delay(500);
      Serial.print(".");
      tentativas++;
    }
    
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("\nWiFi reconectado!");
    } else {
      Serial.println("\nFalha ao reconectar, reiniciando ESP...");
      ESP.restart();
    }
  }
}

void reconnect() {
  int tentativas = 0;
  while (!client.connected() && tentativas < 3) {
    Serial.print("Conectando MQTT...");
    if (client.connect("esp32-ld2420")) {
      Serial.println("OK");
      return;
    } else {
      Serial.print("falhou, rc=");
      Serial.print(client.state());
      Serial.println(" tentando em 2s");
      tentativas++;
      delay(2000);
    }
  }
  
  if (!client.connected()) {
    Serial.println("MQTT falhou após 3 tentativas, verificando WiFi...");
    checkWifiConnection();
  }
}

// Processa linha do LD2420 e retorna distância em cm (-1 se inválido, -2 para ON, -3 para OFF)
// O LD2420 em modo simples envia: "ON" ou "OFF" ou "Range XXX" 
#define PARSE_INVALID -1
#define PARSE_ON -2
#define PARSE_OFF -3

int parseLD2420Line(char* line) {
  // Primeiro verifica se é apenas ON/OFF (sem distância)
  // Ignora mensagens ON/OFF puras, pois usamos o pino de estado para isso
  if (strcmp(line, "ON") == 0 || strcmp(line, "on") == 0) {
    return PARSE_ON; // Mensagem ON pura - ignorar distância
  }
  if (strcmp(line, "OFF") == 0 || strcmp(line, "off") == 0) {
    return PARSE_OFF; // Mensagem OFF pura - ignorar distância
  }
  // Procura por "Range" ou padrão com número de distância real
  // Formatos típicos: "Range 150" ou "mov, 0  150" ou similar
  char* rangePtr = strstr(line, "Range");
  if (rangePtr != NULL) {
    // Encontrou "Range", pega o número depois
    rangePtr += 5; // Pula "Range"
    while (*rangePtr == ' ') rangePtr++; // Pula espaços
    if (*rangePtr >= '0' && *rangePtr <= '9') {
      int distance = atoi(rangePtr);
      if (distance >= 0 && distance <= 800) {
        return distance;
      }
    }
  }
  
  // Procura por padrão "mov" ou "occ" seguido de números (formato alternativo)
  if (strstr(line, "mov") != NULL || strstr(line, "occ") != NULL) {
    char* ptr = line;
    int lastNumber = -1;
    while (*ptr) {
      if (*ptr >= '0' && *ptr <= '9') {
        int num = atoi(ptr);
        if (num > 0 && num <= 800) {
          lastNumber = num; // Guarda o último número válido 
        }
        while (*ptr >= '0' && *ptr <= '9') ptr++; // Pula o número
      } else {
        ptr++;
      }
    }
    if (lastNumber > 0) {
      return lastNumber;
    }
  }
  
  return PARSE_INVALID;
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, RXD2, TXD2); // UART2 para o LD2420
  
  pinMode(LED_PIN, OUTPUT);
  pinMode(SENSOR_OUT_PIN, INPUT); 
  
  setup_wifi();
  client.setServer(mqtt_server, 1883);
  client.setKeepAlive(15);  // Keep-alive de 15 segundos
  client.setSocketTimeout(10);  // Timeout de socket de 10 segundos
  
  Serial.println("HLK-LD2420 MQTT iniciado");
  Serial.println("Usando pino de estado GPIO18 para detecção de presença");
  Serial.print("Memória livre: ");
  Serial.print(ESP.getFreeHeap());
  Serial.println(" bytes");
  Serial.println("Aguardando dados do sensor...");
}

void loop() {
  unsigned long now = millis();
  
  // ========== Verifica WiFi periodicamente ==========
  if (now - lastWifiCheck > WIFI_CHECK_INTERVAL) {
    lastWifiCheck = now;
    checkWifiConnection();
  }
  
  if (now - lastMemCheck > MEM_CHECK_INTERVAL) {
    lastMemCheck = now;
    uint32_t freeHeap = ESP.getFreeHeap();
    Serial.print("Memória livre: ");
    Serial.print(freeHeap);
    Serial.println(" bytes");
    
    // Se memória muito baixa, reinicia
    if (freeHeap < 10000) {
      Serial.println("Memória baixa! Reiniciando...");
      ESP.restart();
    }
  }
  
  // ========== Conexão MQTT (não bloqueante) ==========
  if (!client.connected()) {
    reconnect();
  }
  client.loop();

  // ========== Leitura do pino de estado (OUT) do LD2420 ==========
  bool currentPresence = digitalRead(SENSOR_OUT_PIN) == HIGH;
  
  // Publica estado do pino se mudou ou passou o intervalo
  if (currentPresence != lastPresenceState || (now - lastStatePublish > STATE_PUBLISH_INTERVAL)) {
    lastPresenceState = currentPresence;
    lastStatePublish = now;
    
    // Acende LED baseado no pino de estado
    digitalWrite(LED_PIN, currentPresence ? HIGH : LOW);
    
    // Publica estado de presença baseado no pino OUT
    const char* estadoPin = currentPresence ? "presente" : "ausente";
    client.publish("casa/sensor/presenca_estado", estadoPin);
    
    Serial.print(">>> Pino Estado: ");
    Serial.println(estadoPin);
  }

  // ========== Leitura UART do sensor LD2420 (modo texto/ASCII) ==========
  while (Serial2.available()) {
    char c = Serial2.read();
    
    // Debug: mostra o que está recebendo
    Serial.print(c);
    
    // Acumula até encontrar fim de linha
    if (c == '\n' || c == '\r') {
      if (bufferIndex > 0) {
        buffer[bufferIndex] = '\0'; // Terminador de string
        
        Serial.print("[Recebido] ");
        Serial.println(buffer);
        
        int distance = parseLD2420Line(buffer);
        
        // Só publica distância se for um valor real (>= 0), ignora ON/OFF puros
        if (distance >= 0) {
          unsigned long now = millis();
          
          // Publica se mudou ou passou o intervalo
          if (distance != lastDistance || (now - lastPublish > PUBLISH_INTERVAL)) {
            lastDistance = distance;
            lastPublish = now;
            char distStr[16];
            sprintf(distStr, "%d", distance);
            client.publish("casa/sensor/distancia_cm", distStr);
            
            Serial.print(">>> Publicado - Distancia real: ");
            Serial.print(distance);
            Serial.println(" cm");
          }
        } else if (distance == PARSE_ON) {
          Serial.println(">>> Mensagem ON recebida (usando pino de estado para presença)");
        } else if (distance == PARSE_OFF) {
          Serial.println(">>> Mensagem OFF recebida (usando pino de estado para presença)");
        }
        
        bufferIndex = 0; // Reset buffer
      }
    } else if (bufferIndex < sizeof(buffer) - 1) {
      buffer[bufferIndex++] = c;
    }
  }

  delay(10);  // Delay mínimo para estabilidade, yield() automático
}