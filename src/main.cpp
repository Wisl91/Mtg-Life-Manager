#include <Arduino.h>
#include <esp_random.h>
#include <ESP32Encoder.h>

ESP32Encoder encoder;

constexpr int PIN_BTN = 6;
constexpr int COUNTS_PER_DETENT = 2;
constexpr int DIRECTION = -1;
constexpr uint32_t FAST_MS = 30;
constexpr uint32_t MID_MS  = 80;
constexpr uint32_t DEBOUNCE_MS = 30;
constexpr uint32_t LONG_PRESS_MS = 600;   // NUEVO: más que esto = click largo

// NUEVO: agregamos el modo dados
enum Mode { MODE_VIDA, MODE_MANA, MODE_DADOS, MODE_COUNT };
const char* MODE_NAMES[] = { "VIDA", "MANA", "DADOS" };

int values[MODE_COUNT] = { 40, 0, 0 };   // el tercer valor no se usa (los dados tienen su propia lógica)
Mode mode = MODE_VIDA;

// NUEVO: los dados disponibles y cuál está elegido
const int DICE[] = { 4, 6, 8, 10, 12, 20, 100 };
constexpr int DICE_COUNT = sizeof(DICE) / sizeof(DICE[0]);
int dice_index = 5;   // empieza en D20

int64_t last_count = 0;
uint32_t last_detent_ms = 0;
int last_dir = 0;

int step_for(uint32_t dt) {
    if (dt < FAST_MS) return 5;
    if (dt < MID_MS)  return 2;
    return 1;
}

// NUEVO: los tipos de click que puede devolver el botón
enum ButtonEvent { BTN_NONE, BTN_SHORT, BTN_LONG };

// NUEVO: ahora devuelve qué tipo de click fue, y lo decide al SOLTAR el botón
ButtonEvent read_button() {
    static bool last_state = HIGH;
    static uint32_t last_change = 0;
    static uint32_t pressed_at = 0;

    bool state = digitalRead(PIN_BTN);
    uint32_t now = millis();

    if (state != last_state && now - last_change > DEBOUNCE_MS) {
        last_change = now;
        last_state = state;

        if (state == LOW) {
            pressed_at = now;                       // lo acaban de presionar: anotamos la hora
        } else {                                    // lo acaban de soltar
            if (now - pressed_at >= LONG_PRESS_MS) return BTN_LONG;
            return BTN_SHORT;
        }
    }
    return BTN_NONE;
}

void print_status() {
    Serial.print(MODE_NAMES[mode]);
    Serial.print(": ");
    if (mode == MODE_DADOS) {
        Serial.print("D");
        Serial.println(DICE[dice_index]);
    } else {
        Serial.println(values[mode]);
    }
}

// NUEVO: lanza el dado elegido
void roll_dice() {
    int sides = DICE[dice_index];
    int result = esp_random() % sides + 1;   // número entre 1 y sides
    Serial.print("Tiraste D");
    Serial.print(sides);
    Serial.print(": ");
    Serial.println(result);
}

void setup() {
    Serial.begin(115200);
    pinMode(PIN_BTN, INPUT_PULLUP);
    ESP32Encoder::useInternalWeakPullResistors = puType::up;
    encoder.attachHalfQuad(4, 5);
    encoder.clearCount();
    print_status();
}

void loop() {
    ButtonEvent ev = read_button();

    if (ev == BTN_LONG) {                           // click largo: cambia de modo
        mode = (Mode)((mode + 1) % MODE_COUNT);
        Serial.print("Cambio a modo ");
        print_status();
    } else if (ev == BTN_SHORT && mode == MODE_DADOS) {   // click corto en dados: lanza
        roll_dice();
    }

    int64_t count = encoder.getCount();
    int diff = (int)(count - last_count);
    int detents = diff / COUNTS_PER_DETENT;

    if (detents != 0) {
        last_count += detents * COUNTS_PER_DETENT;

        if (mode == MODE_DADOS) {
            // en dados, la perilla elige el dado (sin aceleración)
            dice_index = constrain(dice_index + detents * DIRECTION, 0, DICE_COUNT - 1);
            print_status();
        } else {
            // en vida y mana, la perilla cambia el valor con aceleración
            uint32_t now = millis();
            uint32_t dt = now - last_detent_ms;

            int dir = (detents > 0) ? 1 : -1;
            if (dir != last_dir) dt = 1000;
            last_dir = dir;
            last_detent_ms = now;

            int step = step_for(dt);
            values[mode] += detents * step * DIRECTION;
            if (mode == MODE_MANA && values[mode] < 0) values[mode] = 0;
            print_status();
        }
    }
}