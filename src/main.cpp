#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>

// ==================================================
// CONFIGURACIÓN WiFi - CÁMBIALOS POR TUS DATOS
// ==================================================
const char* ssid = "MOVISTAR_3140";
const char* password = "ySbhzrmtqvdvG8PkuSE4";

// ==================================================
// CONFIGURACIÓN DEL PIN DE ENTRADA
// ==================================================
#define PIN_SENAL 4          // GPIO4 para la señal a medir

// ==================================================
// CONFIGURACIÓN DE LA COLA CIRCULAR
// ==================================================
#define TAMANO_COLA 20        // Número de muestras a almacenar

// Variables para la cola circular
volatile unsigned long tiempos[TAMANO_COLA];      // Almacena los periodos en microsegundos
volatile int indiceLlenado = 0;                   // Dónde se guarda el próximo dato
volatile int indiceVaciado = 0;                   // Desde dónde se lee el próximo dato
volatile int colaLlena = 0;                       // Bandera para indicar si la cola está llena

// Variables para medición de tiempo
volatile unsigned long ultimoTiempo = 0;          // Último momento de interrupción
volatile unsigned long periodoActual = 0;         // Periodo medido actual

// Variables para el cálculo de frecuencias
float frecuencias[TAMANO_COLA];                   // Frecuencias calculadas (1/periodo)
float fMax = 0;                                    // Frecuencia máxima
float fMin = 999999;                               // Frecuencia mínima (inicial muy alta)
float fProm = 0;                                   // Frecuencia promedio
int muestrasValidas = 0;                           // Contador de muestras válidas

// Para protección de variables compartidas (ISR vs loop)
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

// Servidor web
WebServer server(80);

// ==================================================
// ISR: Se ejecuta en cada flanco de subida (RISING)
// ==================================================
void IRAM_ATTR medirPeriodo() {
  unsigned long ahora = micros();  // Tiempo actual en microsegundos
  
  if (ultimoTiempo != 0) {
    // Calculamos el periodo (tiempo entre este pulso y el anterior)
    periodoActual = ahora - ultimoTiempo;
    
    // Guardamos en la cola circular
    tiempos[indiceLlenado] = periodoActual;
    
    // Actualizamos el índice de llenado (circular)
    indiceLlenado = (indiceLlenado + 1) % TAMANO_COLA;
    
    // Si alcanzamos al índice de vaciado, la cola está llena
    if (indiceLlenado == indiceVaciado) {
      colaLlena = 1;
      // Avanzamos el índice de vaciado para no sobrescribir (sobrescribimos el más antiguo)
      indiceVaciado = (indiceVaciado + 1) % TAMANO_COLA;
    }
  }
  
  ultimoTiempo = ahora;
}

// ==================================================
// Función para procesar los datos de la cola
// ==================================================
void procesarDatos() {
  // Solo si hay datos nuevos
  if (indiceVaciado != indiceLlenado || colaLlena) {
    
    // Vaciamos todos los datos nuevos
    while (indiceVaciado != indiceLlenado || colaLlena) {
      
      // Obtenemos el periodo del índice de vaciado
      unsigned long periodo = tiempos[indiceVaciado];
      
      // Calculamos frecuencia en Hz (periodo en microsegundos -> segundos)
      float frecuencia = 1000000.0 / periodo;  // 1e6 / periodo_us
      
      // Guardamos en el array de frecuencias
      frecuencias[indiceVaciado] = frecuencia;
      
      // Actualizar máximos y mínimos
      if (frecuencia > fMax) fMax = frecuencia;
      if (frecuencia < fMin) fMin = frecuencia;
      
      // Avanzamos índice de vaciado
      indiceVaciado = (indiceVaciado + 1) % TAMANO_COLA;
      
      // Si hemos vaciado todos, quitamos bandera de llena
      if (indiceVaciado == indiceLlenado) {
        colaLlena = 0;
      }
      
      muestrasValidas++;
    }
    
    // Calcular promedio
    float suma = 0;
    int contador = 0;
    int idx = indiceVaciado;  // Empezamos desde el principio
    
    // Sumamos todas las frecuencias válidas
    while (contador < TAMANO_COLA && frecuencias[idx] > 0) {
      suma += frecuencias[idx];
      contador++;
      idx = (idx + 1) % TAMANO_COLA;
      if (idx == indiceVaciado) break;  // Evitamos bucle infinito
    }
    
    if (contador > 0) {
      fProm = suma / contador;
    }
  }
}

// ==================================================
// Manejador de la página principal
// ==================================================
void handleRoot() {
  String html = "<!DOCTYPE html><html>";
  html += "<head><meta charset='UTF-8'><meta name='viewport' content='width=device-width, initial-scale=1'>";
  html += "<title>Medidor de Frecuencia ESP32</title>";
  html += "<style>";
  html += "body { font-family: Arial; text-align: center; margin: 20px; background: #f5f5f5; }";
  html += "h1 { color: #2c3e50; }";
  html += ".card { background: white; border-radius: 10px; padding: 20px; margin: 20px auto; max-width: 600px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); }";
  html += ".valor { font-size: 2.5em; color: #2980b9; font-weight: bold; }";
  html += ".etiqueta { font-size: 1.2em; color: #7f8c8d; margin-bottom: 5px; }";
  html += "button { background: #3498db; color: white; border: none; padding: 12px 30px; border-radius: 5px; font-size: 1.1em; cursor: pointer; margin-top: 20px; }";
  html += "button:hover { background: #2980b9; }";
  html += ".footer { margin-top: 30px; color: #95a5a6; font-size: 0.9em; }";
  html += "</style>";
  html += "</head><body>";
  html += "<h1>📊 Medidor de Frecuencia con ESP32</h1>";
  html += "<div class='card'>";
  html += "<div class='etiqueta'>🔺 Frecuencia Máxima</div>";
  html += "<div class='valor' id='fmax'>0 Hz</div>";
  html += "</div>";
  html += "<div class='card'>";
  html += "<div class='etiqueta'>🔻 Frecuencia Mínima</div>";
  html += "<div class='valor' id='fmin'>0 Hz</div>";
  html += "</div>";
  html += "<div class='card'>";
  html += "<div class='etiqueta'>📈 Frecuencia Promedio</div>";
  html += "<div class='valor' id='fprom'>0 Hz</div>";
  html += "</div>";
  html += "<button onclick='actualizar()'>🔄 Actualizar Ahora</button>";
  html += "<div class='footer'>Actualización automática cada 2 segundos</div>";
  html += "<script>";
  html += "function actualizar() {";
  html += "  fetch('/datos').then(response => response.json()).then(data => {";
  html += "    document.getElementById('fmax').innerText = data.fmax.toFixed(2) + ' Hz';";
  html += "    document.getElementById('fmin').innerText = data.fmin.toFixed(2) + ' Hz';";
  html += "    document.getElementById('fprom').innerText = data.fprom.toFixed(2) + ' Hz';";
  html += "  }).catch(error => console.log('Error:', error));";
  html += "}";
  html += "setInterval(actualizar, 2000);";  // Actualiza cada 2 segundos
  html += "window.onload = actualizar;";      // Actualiza al cargar la página
  html += "</script>";
  html += "</body></html>";
  
  server.send(200, "text/html", html);
}

// ==================================================
// Manejador de datos en formato JSON
// ==================================================
void handleDatos() {
  String json = "{";
  json += "\"fmax\":" + String(fMax) + ",";
  json += "\"fmin\":" + String(fMin) + ",";
  json += "\"fprom\":" + String(fProm);
  json += "}";
  
  server.send(200, "application/json", json);
}

// ==================================================
// SETUP
// ==================================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  Serial.println("\n=================================");
  Serial.println("Medidor de Frecuencia con Cola Circular");
  Serial.println("=================================");
  
  // Configurar pin de interrupción
  pinMode(PIN_SENAL, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_SENAL), medirPeriodo, RISING);
  Serial.printf("Interrupción configurada en GPIO%d (RISING)\n", PIN_SENAL);
  
  // Inicializar array de frecuencias
  for (int i = 0; i < TAMANO_COLA; i++) {
    frecuencias[i] = 0;
  }
  
  // Conectar a WiFi
  Serial.print("Conectando a WiFi");
  WiFi.begin(ssid, password);
  
  int intentos = 0;
  while (WiFi.status() != WL_CONNECTED && intentos < 40) {
    delay(500);
    Serial.print(".");
    intentos++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ Conectado a WiFi!");
    Serial.print("📡 Dirección IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n❌ No se pudo conectar a WiFi");
    Serial.println("El servidor web no estará disponible");
  }
  
  // Configurar rutas del servidor web
  server.on("/", handleRoot);
  server.on("/datos", handleDatos);
  
  server.begin();
  Serial.println("🌐 Servidor web iniciado");
  Serial.println("Abre un navegador y visita: http://" + WiFi.localIP().toString());
  Serial.println("=================================\n");
}

// ==================================================
// LOOP PRINCIPAL
// ==================================================
void loop() {
  server.handleClient();     // Atender peticiones web
  procesarDatos();           // Procesar los datos de la cola
  
  // Mostrar información por el monitor serie cada 5 segundos
  static unsigned long lastSerial = 0;
  if (millis() - lastSerial > 5000) {
    lastSerial = millis();
    Serial.printf("📊 Fmax: %.2f Hz | Fmin: %.2f Hz | Fprom: %.2f Hz | Muestras: %d\n", 
                  fMax, fMin, fProm, muestrasValidas);
  }
  
  delay(10);  // Pequeña pausa para no saturar
}