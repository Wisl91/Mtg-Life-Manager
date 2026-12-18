#include <Arduino.h>
#include <esp_random.h>
#include <ESP32Encoder.h>

// ---------- Configuración (ajustable) ----------
constexpr int PIN_ENC_A = 4;
constexpr int PIN_ENC_B = 5;
constexpr int PIN_BTN   = 6;

constexpr int COUNTS_PER_DETENT = 2;     // cuentas por muesca (1, 2 o 4 según la perilla)
constexpr int DIRECTION = -1;            // 1 = normal, -1 = invertido

constexpr uint32_t FAST_MS       = 30;   // menos de esto entre muescas = paso de 5
constexpr uint32_t MID_MS        = 80;   // menos de esto = paso de 2
constexpr uint32_t DEBOUNCE_MS   = 30;   // anti-rebote del botón
constexpr uint32_t LONG_PRESS_MS = 600;  // más que esto = click largo

constexpr int MAX_DICE = 10;             // máximo de dados por tirada

// ---------- Tipos ----------
enum Mode { MODE_VIDA, MODE_MANA, MODE_DADOS, MODE_CANTIDAD, MODE_COUNT };
enum ButtonEvent { BTN_NONE, BTN_SHORT, BTN_LONG };

const char* MODE_NAMES[] = { "VIDA", "MANA", "DADOS", "CANTIDAD" };

// ---------- Estado ----------
ESP32Encoder encoder;

int values[MODE_COUNT] = { 40, 0, 0, 0 };   // vida, mana (los otros dos no se usan)
Mode mode = MODE_VIDA;

const int DICE[] = { 4, 6, 8, 10, 12, 20, 100 };
constexpr int DICE_COUNT = sizeof(DICE) / sizeof(DICE[0]);
int dice_index = 5;                      // empieza en D20
int dice_count = 1;                      // cuántos dados se tiran

int64_t last_count = 0;
uint32_t last_detent_ms = 0;
int last_dir = 0;

// ---------- Funciones ----------
bool is_dice_mode() {
    return mode == MODE_DADOS || mode == MODE_CANTIDAD;
}

int step_for(uint32_t dt) {
    if (dt < FAST_MS) return 5;
    if (dt < MID_MS)  return 2;
    return 1;
}

// Devuelve el tipo de click, decidido al soltar el botón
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
            pressed_at = now;                         // presionado: anotamos la hora
        } else {                                      // soltado
            if (now - pressed_at >= LONG_PRESS_MS) return BTN_LONG;
            return BTN_SHORT;
        }
    }
    return BTN_NONE;
}

void print_status() {
    Serial.print(MODE_NAMES[mode]);
    Serial.print(": ");
    if (is_dice_mode()) {
        Serial.print(dice_count);                     // por ejemplo "3D6"
        Serial.print("D");
        Serial.println(DICE[dice_index]);
    } else {
        Serial.println(values[mode]);
    }
}

void roll_dice() {
    int sides = DICE[dice_index];
    int total = 0;

    Serial.print("Tiraste ");
    Serial.print(dice_count);
    Serial.print("D");
    Serial.print(sides);
    Serial.print(": ");

    for (int i = 0; i < dice_count; i++) {
        int result = esp_random() % sides + 1;        // número entre 1 y sides
        total += result;
        Serial.print(result);
        if (i < dice_count - 1) Serial.print(", ");
    }

    if (dice_count > 1) {
        Serial.print("  = ");
        Serial.print(total);
    }
    Serial.println();
}

// ---------- Programa ----------
void setup() {
    Serial.begin(115200);
    pinMode(PIN_BTN, INPUT_PULLUP);
    ESP32Encoder::useInternalWeakPullResistors = puType::up;
    encoder.attachHalfQuad(PIN_ENC_A, PIN_ENC_B);
    encoder.clearCount();
    print_status();
}

void loop() {
    // Botón: click largo cambia de modo, click corto lanza dados (en modos de dados)
    ButtonEvent ev = read_button();
    if (ev == BTN_LONG) {
        mode = (Mode)((mode + 1) % MODE_COUNT);
        Serial.print("Cambio a modo ");
        print_status();
    } else if (ev == BTN_SHORT && is_dice_mode()) {
        roll_dice();
    }

    // Perilla
    int64_t count = encoder.getCount();
    int diff = (int)(count - last_count);
    int detents = diff / COUNTS_PER_DETENT;

    if (detents != 0) {
        last_count += detents * COUNTS_PER_DETENT;

        if (mode == MODE_DADOS) {
            // Elegir tipo de dado, en ciclo
            dice_index = ((dice_index + detents * DIRECTION) % DICE_COUNT + DICE_COUNT) % DICE_COUNT;
            print_status();
        } else if (mode == MODE_CANTIDAD) {
            // Elegir cuántos dados, con topes de 1 a MAX_DICE
            dice_count = constrain(dice_count + detents * DIRECTION, 1, MAX_DICE);
            print_status();
        } else {
            // Vida y mana, con aceleración
            uint32_t now = millis();
            uint32_t dt = now - last_detent_ms;

            int dir = (detents > 0) ? 1 : -1;
            if (dir != last_dir) dt = 1000;           // cambio de dirección: empieza lento
            last_dir = dir;
            last_detent_ms = now;

            values[mode] += detents * step_for(dt) * DIRECTION;
            if (mode == MODE_MANA && values[mode] < 0) values[mode] = 0;
            print_status();
        }
    }
}