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

constexpr int MAX_DICE     = 10;         // máximo de dados por tirada
constexpr int NUM_PLAYERS  = 6;          // fuentes de daño de comandante: P1..P6
constexpr int CMDR_LIMIT   = 21;         // 21 de un mismo comandante = eliminado
constexpr int POISON_LIMIT = 10;         // 10 de veneno = eliminado

// ---------- Tipos ----------
enum Mode { MODE_VIDA, MODE_MANA, MODE_CMDR, MODE_CONTADORES, MODE_DADOS, MODE_CANTIDAD, MODE_COUNT };
enum ButtonEvent { BTN_NONE, BTN_SHORT, BTN_LONG };
enum CounterType { CNT_POISON, CNT_ENERGY, CNT_EXPERIENCE, CNT_RAD, CNT_TAX, CNT_STORM, CNT_SPEED, CNT_COUNT };

const char* MODE_NAMES[]    = { "VIDA", "MANA", "CMDR", "CONTADORES", "DADOS", "CANTIDAD" };
const char* COUNTER_NAMES[] = { "POISON", "ENERGY", "EXPERIENCE", "RAD", "CMDR TAX", "STORM", "SPEED" };
const int   COUNTER_MAX[]   = { 99, 99, 99, 99, 99, 99, 4 };   // tope de cada contador

// ---------- Estado ----------
ESP32Encoder encoder;

int values[MODE_COUNT] = { 40, 0 };      // [0] = vida, [1] = mana (los demás no se usan)
Mode mode = MODE_VIDA;

bool monarch = false;                    // ¿eres el monarca?

int cmdr_damage[NUM_PLAYERS] = { 0 };    // daño recibido de P1..P6
int cmdr_selected = 0;                   // fuente elegida (0 = P1)

int counters[CNT_COUNT] = { 0 };         // valor de cada contador
int counter_selected = 0;                // contador elegido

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

    switch (mode) {
        case MODE_DADOS:
        case MODE_CANTIDAD:
            Serial.print(dice_count);                 // por ejemplo "3D6"
            Serial.print("D");
            Serial.print(DICE[dice_index]);
            break;

        case MODE_CMDR:
            for (int i = 0; i < NUM_PLAYERS; i++) {   // muestra las 6 fuentes, la elegida entre [ ]
                Serial.print(i == cmdr_selected ? "[" : " ");
                Serial.print("P");
                Serial.print(i + 1);
                Serial.print("=");
                Serial.print(cmdr_damage[i]);
                Serial.print(i == cmdr_selected ? "]" : " ");
            }
            break;

        case MODE_CONTADORES:
            Serial.print(COUNTER_NAMES[counter_selected]);
            Serial.print(" = ");
            Serial.print(counters[counter_selected]);
            if (counter_selected == CNT_TAX) {        // el impuesto es +2 de mana por cada lanzamiento
                Serial.print("  (+");
                Serial.print(counters[CNT_TAX] * 2);
                Serial.print(" mana)");
            }
            break;

        default:                                      // VIDA y MANA
            Serial.print(values[mode]);
            break;
    }

    if (monarch) Serial.print("  [MONARCA]");
    Serial.println();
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
    // Botón
    ButtonEvent ev = read_button();
    if (ev == BTN_LONG) {
        // Click largo: cambia de modo
        mode = (Mode)((mode + 1) % MODE_COUNT);
        Serial.print("Cambio a modo ");
        print_status();
    } else if (ev == BTN_SHORT) {
        // Click corto: depende del modo
        switch (mode) {
            case MODE_VIDA:
                monarch = !monarch;
                Serial.println(monarch ? "Ahora eres el MONARCA" : "Ya no eres el monarca");
                break;
            case MODE_CMDR:
                cmdr_selected = (cmdr_selected + 1) % NUM_PLAYERS;
                print_status();
                break;
            case MODE_CONTADORES:
                counter_selected = (counter_selected + 1) % CNT_COUNT;
                print_status();
                break;
            case MODE_DADOS:
            case MODE_CANTIDAD:
                roll_dice();
                break;
            default:
                break;
        }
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

        } else if (mode == MODE_CMDR) {
            // Daño de la fuente elegida, de 0 a 21
            cmdr_damage[cmdr_selected] = constrain(cmdr_damage[cmdr_selected] + detents * DIRECTION, 0, CMDR_LIMIT);
            print_status();
            if (cmdr_damage[cmdr_selected] >= CMDR_LIMIT) {
                Serial.print("*** P");
                Serial.print(cmdr_selected + 1);
                Serial.println(" te hizo 21 de dano de comandante: ELIMINADO ***");
            }

        } else if (mode == MODE_CONTADORES) {
            // Valor del contador elegido, de 0 a su tope
            counters[counter_selected] = constrain(counters[counter_selected] + detents * DIRECTION, 0, COUNTER_MAX[counter_selected]);
            print_status();
            if (counter_selected == CNT_POISON && counters[CNT_POISON] >= POISON_LIMIT) {
                Serial.println("*** 10 contadores de veneno: ELIMINADO ***");
            }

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