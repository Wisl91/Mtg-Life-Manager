#include <Arduino.h>
#include <ESP32Encoder.h>

ESP32Encoder encoder;

constexpr int COUNTS_PER_DETENT = 2;
constexpr int DIRECTION = -1;   // 1 = normal, -1 = invertido

int life_total = 40;
int64_t last_count = 0;

void setup() {
    Serial.begin(115200);
    ESP32Encoder::useInternalWeakPullResistors = puType::up;
    encoder.attachHalfQuad(4, 5);
    encoder.clearCount();

    Serial.print("Vida inicial: ");
    Serial.println(life_total);
}

void loop() {
    int64_t count = encoder.getCount();
    int diff = (int)(count - last_count);
    int steps = diff / COUNTS_PER_DETENT;

    if (steps != 0) {
        life_total += steps * DIRECTION;   // <-- esta es la línea que cambió
        last_count += steps * COUNTS_PER_DETENT;
        Serial.print("Vida: ");
        Serial.println(life_total);
    }
}