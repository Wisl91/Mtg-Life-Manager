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

constexpr int MAX_DICE       = 10;       // máximo de dados por tirada
constexpr int MAX_PLAYERS    = 6;        // tamaño máximo de la mesa
constexpr int DEFAULT_PLAYERS = 4;       // tamaño por defecto
constexpr int CMDR_LIMIT     = 21;       // 21 de un mismo comandante = eliminado
constexpr int POISON_LIMIT   = 10;       // 10 de veneno = eliminado

// ---------- Tipos ----------
enum Mode { MODE_VIDA, MODE_MANA, MODE_CMDR, MODE_CONTADORES, MODE_DADOS, MODE_CANTIDAD, MODE_AJUSTES, MODE_COUNT };
enum ButtonEvent { BTN_NONE, BTN_SHORT, BTN_LONG };
enum CounterType { CNT_POISON, CNT_ENERGY, CNT_EXPERIENCE, CNT_RAD, CNT_TAX, CNT_STORM, CNT_SPEED, CNT_COUNT };
enum SettingType { SET_PLAYERS, SET_SEAT, SET_AUTOLIFE, SET_COUNT };

const char* MODE_NAMES[]    = { "VIDA", "MANA", "CMDR", "CONTADORES", "DADOS", "CANTIDAD", "AJUSTES" };
const char* COUNTER_NAMES[] = { "POISON", "ENERGY", "EXPERIENCE", "RAD", "CMDR TAX", "STORM", "SPEED" };
const int   COUNTER_MAX[]   = { 99, 99, 99, 99, 99, 99, 4 };
const char* SETTING_NAMES[] = { "JUGADORES", "MI ASIENTO", "AUTO-VIDA" };

// ---------- Estado ----------
ESP32Encoder encoder;

int values[MODE_COUNT] = { 40, 0 };      // [0] = vida, [1] = mana (los demás no se usan)
Mode mode = MODE_VIDA;

bool monarch = false;                    // ¿eres el monarca?

int num_players = DEFAULT_PLAYERS;       // jugadores en la mesa
int my_seat = 0;                         // tu asiento (0 = P1)
bool auto_life = true;                   // el daño de comandante también resta vida
int setting_selected = 0;

int cmdr_damage[MAX_PLAYERS] = { 0 };    // daño recibido de cada asiento
int cmdr_selected = 1;                   // fuente elegida (empieza en P2)

int counters[CNT_COUNT] = { 0 };
int counter_selected = 0;

const int DICE[] = { 4, 6, 8, 10, 12, 20, 100 };
constexpr int DICE_COUNT = sizeof(DICE) / sizeof(DICE[0]);
int dice_index = 5;                      // empieza en D20
int dice_count = 1;                      // cuántos dados se tiran

int64_t last_count = 0;
uint32_t last_detent_ms = 0;
int last_dir = 0;

// ---------- Utilidades ----------
bool is_dice_mode() {
    return mode == MODE_DADOS || mode == MODE_CANTIDAD;
}

int step_for(uint32_t dt) {
    if (dt < FAST_MS) return 5;
    if (dt < MID_MS)  return 2;
    return 1;
}

// Siguiente asiento después de "from" que no sea el tuyo
int next_source(int from) {
    for (int step = 1; step <= num_players; step++) {
        int seat = (from + step) % num_players;
        if (seat != my_seat) return seat;
    }
    return from;
}

// Si la fuente elegida ya no es válida (cambió la mesa o tu asiento), elige otra
void fix_selected_source() {
    if (cmdr_selected >= num_players || cmdr_selected == my_seat) {
        cmdr_selected = next_source(my_seat);
    }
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
            for (int i = 0; i < num_players; i++) {   // todas las fuentes menos tu asiento
                if (i == my_seat) continue;
                Serial.print(i == cmdr_selected ? "[" : " ");
                Serial.print("P");
                Serial.print(i + 1);
                Serial.print("=");
                Serial.print(cmdr_damage[i]);
                Serial.print(i == cmdr_selected ? "]" : " ");
            }
            if (auto_life) {
                Serial.print("  | VIDA ");
                Serial.print(values[MODE_VIDA]);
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

        case MODE_AJUSTES:
            Serial.print(SETTING_NAMES[setting_selected]);
            Serial.print(" = ");
            if (setting_selected == SET_PLAYERS) {
                Serial.print(num_players);
            } else if (setting_selected == SET_SEAT) {
                Serial.print("P");
                Serial.print(my_seat + 1);
            } else {
                Serial.print(auto_life ? "SI" : "NO");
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

// ---------- Acciones (hoy las llaman la perilla y el teclado; mañana, la pantalla táctil) ----------
void set_mode(Mode m) {
    mode = m;
    Serial.print("Cambio a modo ");
    print_status();
}

void on_short_click() {
    switch (mode) {
        case MODE_VIDA:
            monarch = !monarch;
            Serial.println(monarch ? "Ahora eres el MONARCA" : "Ya no eres el monarca");
            break;
        case MODE_CMDR:
            cmdr_selected = next_source(cmdr_selected);
            print_status();
            break;
        case MODE_CONTADORES:
            counter_selected = (counter_selected + 1) % CNT_COUNT;
            print_status();
            break;
        case MODE_AJUSTES:
            setting_selected = (setting_selected + 1) % SET_COUNT;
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

void on_knob(int detents) {
    int delta = detents * DIRECTION;                  // cuántas unidades, ya con el sentido correcto

    if (mode == MODE_DADOS) {
        // Elegir tipo de dado, en ciclo
        dice_index = ((dice_index + delta) % DICE_COUNT + DICE_COUNT) % DICE_COUNT;
        print_status();

    } else if (mode == MODE_CANTIDAD) {
        // Elegir cuántos dados, con topes de 1 a MAX_DICE
        dice_count = constrain(dice_count + delta, 1, MAX_DICE);
        print_status();

    } else if (mode == MODE_CMDR) {
        // Daño de la fuente elegida, de 0 a 21; también ajusta la vida si está activado
        int old_damage = cmdr_damage[cmdr_selected];
        int new_damage = constrain(old_damage + delta, 0, CMDR_LIMIT);
        cmdr_damage[cmdr_selected] = new_damage;
        if (auto_life) values[MODE_VIDA] -= (new_damage - old_damage);
        print_status();
        if (new_damage >= CMDR_LIMIT && old_damage < CMDR_LIMIT) {   // solo al cruzar el límite
            Serial.print("*** P");
            Serial.print(cmdr_selected + 1);
            Serial.println(" te hizo 21 de dano de comandante: ELIMINADO ***");
        }

    } else if (mode == MODE_CONTADORES) {
        // Valor del contador elegido, de 0 a su tope
        int old_value = counters[counter_selected];
        int new_value = constrain(old_value + delta, 0, COUNTER_MAX[counter_selected]);
        counters[counter_selected] = new_value;
        print_status();
        if (counter_selected == CNT_POISON && new_value >= POISON_LIMIT && old_value < POISON_LIMIT) {
            Serial.println("*** 10 contadores de veneno: ELIMINADO ***");
        }

    } else if (mode == MODE_AJUSTES) {
        // Ajustes de la partida
        if (setting_selected == SET_PLAYERS) {
            num_players = constrain(num_players + delta, 2, MAX_PLAYERS);
            if (my_seat >= num_players) my_seat = num_players - 1;
        } else if (setting_selected == SET_SEAT) {
            my_seat = constrain(my_seat + delta, 0, num_players - 1);
        } else {
            auto_life = !auto_life;                   // cualquier giro lo activa o desactiva
        }
        fix_selected_source();
        print_status();

    } else {
        // Vida y mana, con aceleración
        uint32_t now = millis();
        uint32_t dt = now - last_detent_ms;

        int dir = (detents > 0) ? 1 : -1;
        if (dir != last_dir) dt = 1000;               // cambio de dirección: empieza lento
        last_dir = dir;
        last_detent_ms = now;

        values[mode] += detents * step_for(dt) * DIRECTION;
        if (mode == MODE_MANA && values[mode] < 0) values[mode] = 0;
        print_status();
    }
}

// ---------- Programa ----------
void setup() {
    Serial.begin(115200);
    pinMode(PIN_BTN, INPUT_PULLUP);
    ESP32Encoder::useInternalWeakPullResistors = puType::up;
    encoder.attachHalfQuad(PIN_ENC_A, PIN_ENC_B);
    encoder.clearCount();

    fix_selected_source();

    Serial.print("Atajos (escribe el numero y Enter en el monitor serie): ");
    for (int i = 0; i < MODE_COUNT; i++) {
        Serial.print(i + 1);
        Serial.print("=");
        Serial.print(MODE_NAMES[i]);
        Serial.print("  ");
    }
    Serial.println();
    print_status();
}

void loop() {
    // Teclado (monitor serie): atajo directo a un modo. Hará de "pantalla táctil" por ahora.
    while (Serial.available()) {
        char c = Serial.read();
        if (c >= '1' && c < '1' + MODE_COUNT) set_mode((Mode)(c - '1'));
    }

    // Botón
    ButtonEvent ev = read_button();
    if (ev == BTN_LONG) {
        set_mode((Mode)((mode + 1) % MODE_COUNT));
    } else if (ev == BTN_SHORT) {
        on_short_click();
    }

    // Perilla
    int64_t count = encoder.getCount();
    int diff = (int)(count - last_count);
    int detents = diff / COUNTS_PER_DETENT;

    if (detents != 0) {
        last_count += detents * COUNTS_PER_DETENT;
        on_knob(detents);
    }
}