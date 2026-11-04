/*
  BAROFIX external sensor firmware · RDRP Studio
  https://rdrp-studio.github.io/barofix-web/
  MIT License — Copyright (c) 2026 RDRP Studio
  Permission is hereby granted, free of charge, to any person obtaining a copy of this software
  and associated documentation files (the "Software"), to deal in the Software without restriction,
  including without limitation the rights to use, copy, modify, merge, publish, distribute,
  sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
  furnished to do so, subject to the following conditions: The above copyright notice and this
  permission notice shall be included in all copies or substantial portions of the Software.
  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
  NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
  NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
  DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

/*
  BAROFIX · sensor externo de presión (USB y Bluetooth)
  ESP32-C3 SuperMini + GY-BMP280 (3,3 V) — RDRP Studio — v2.1

  Conexiones (todas en el mismo lado de la placa ESP32-C3):
    BMP280 VCC  ->  3.3
    BMP280 GND  ->  G
    BMP280 SDA  ->  GPIO 4
    BMP280 SCL  ->  GPIO 3

  Cada 2 segundos:
    · Por USB envía una línea:  P=1013.25 T=21.4   (o ERR=NOSENSOR)
    · Por Bluetooth (BLE) notifica el servicio estándar «Environmental Sensing» (0x181A):
        Pressure    (0x2A6D)  uint32, décimas de pascal  (0 = sensor sin respuesta)
        Temperature (0x2A6E)  sint16, centésimas de °C
      Nombre visible: BAROFIX-XXXX (las últimas cifras salen de la placa).
      Admite varios móviles o tablets conectados a la vez.

  Arduino IDE: placa «ESP32C3 Dev Module», «USB CDC On Boot: Enabled».
  Librería: «Adafruit BMP280 Library». Bluetooth: incluido en el paquete esp32.
*/

#include <Wire.h>
#include <Adafruit_BMP280.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLE2902.h>

const int PIN_SDA = 4;
const int PIN_SCL = 3;
const unsigned long INTERVALO_MS = 2000;

Adafruit_BMP280 bmp;
bool sensorOk = false;

BLECharacteristic *chPresion = nullptr;
BLECharacteristic *chTemp = nullptr;
volatile int clientes = 0;   // móviles o tablets conectados a la vez

// El sensor sigue anunciándose aunque ya haya alguien conectado, para que otros
// dispositivos puedan conectarse también (las lecturas se envían a todos).
class ServidorCB : public BLEServerCallbacks {
  void onConnect(BLEServer *s) override {
    clientes++;
    BLEDevice::startAdvertising();
  }
  void onDisconnect(BLEServer *s) override {
    if (clientes > 0) clientes--;
    BLEDevice::startAdvertising();   // vuelve a anunciarse para que BAROFIX reconecte
  }
};

bool iniciarSensor() {
  if (bmp.begin(0x76) || bmp.begin(0x77)) {
    bmp.setSampling(Adafruit_BMP280::MODE_NORMAL,
                    Adafruit_BMP280::SAMPLING_X2,
                    Adafruit_BMP280::SAMPLING_X16,
                    Adafruit_BMP280::FILTER_X16,
                    Adafruit_BMP280::STANDBY_MS_500);
    return true;
  }
  return false;
}

void iniciarBluetooth() {
  uint64_t mac = ESP.getEfuseMac();
  char nombre[16];
  snprintf(nombre, sizeof(nombre), "BAROFIX-%04X", (unsigned)((mac >> 32) & 0xFFFF));
  BLEDevice::init(nombre);

  BLEServer *servidor = BLEDevice::createServer();
  servidor->setCallbacks(new ServidorCB());

  BLEService *ess = servidor->createService(BLEUUID((uint16_t)0x181A));
  chPresion = ess->createCharacteristic(BLEUUID((uint16_t)0x2A6D),
                BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  chPresion->addDescriptor(new BLE2902());
  chTemp = ess->createCharacteristic(BLEUUID((uint16_t)0x2A6E),
             BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  chTemp->addDescriptor(new BLE2902());
  ess->start();

  BLEAdvertising *anuncio = BLEDevice::getAdvertising();
  anuncio->addServiceUUID(BLEUUID((uint16_t)0x181A));
  anuncio->setScanResponse(true);
  BLEDevice::startAdvertising();
}

void publicar(uint32_t decimasPa, int16_t centesimasC) {
  if (!chPresion) return;
  chPresion->setValue((uint8_t *)&decimasPa, 4);
  chTemp->setValue((uint8_t *)&centesimasC, 2);
  if (clientes > 0) {
    chPresion->notify();
    chTemp->notify();
  }
}

void setup() {
  Serial.begin(115200);
  Wire.begin(PIN_SDA, PIN_SCL);
  delay(200);
  sensorOk = iniciarSensor();
  iniciarBluetooth();
}

void loop() {
  static unsigned long ultimo = 0;
  if (millis() - ultimo < INTERVALO_MS) return;
  ultimo = millis();

  if (!sensorOk) sensorOk = iniciarSensor();
  if (!sensorOk) {
    Serial.println("ERR=NOSENSOR");
    publicar(0, 0);
    return;
  }

  float pa = bmp.readPressure();
  float t = bmp.readTemperature();
  float hPa = pa / 100.0;
  if (isnan(hPa) || hPa < 300 || hPa > 1200) {
    Serial.println("ERR=NOSENSOR");
    publicar(0, 0);
    sensorOk = false;
    return;
  }
  Serial.print("P=");
  Serial.print(hPa, 2);
  Serial.print(" T=");
  Serial.println(t, 1);
  publicar((uint32_t)lroundf(pa * 10.0f), (int16_t)lroundf(t * 100.0f));
}
