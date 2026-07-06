#include "button_task.h"
#include "config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "btn";

QueueHandle_t button_event_queue = NULL;

/* ----- ISR -> task signalling ------------------------------------------ */

static EventGroupHandle_t btn_event_group;
#define BTN_FRONT_BIT  (1 << 0)
#define BTN_SIDE_BIT   (1 << 1)
#define BTN_ALL_BITS   (BTN_FRONT_BIT | BTN_SIDE_BIT)

static void IRAM_ATTR btn_isr_handler(void *arg)
{
    uint32_t pin = (uint32_t)arg;
    EventBits_t bit = (pin == PIN_BTN_FRONT) ? BTN_FRONT_BIT : BTN_SIDE_BIT;
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xEventGroupSetBitsFromISR(btn_event_group, bit, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

/* ----- helpers ---------------------------------------------------------- */

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static inline bool gpio_is_pressed(gpio_num_t pin)
{
    return gpio_get_level(pin) == 0;
}

static void post_event(btn_event_type_t type)
{
    btn_event_t evt = {.type = type, .timestamp_ms = now_ms()};
    if (xQueueSend(button_event_queue, &evt, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Event queue full, dropped event %d", type);
    }
}

/* ----- button state machine types --------------------------------------- */

typedef enum {
    ST_IDLE,
    ST_PRESS_DEBOUNCE,
    ST_HELD,
    ST_LONG_PRESS,
    ST_WAIT_DOUBLE,
    ST_PRESS2_DEBOUNCE,
    ST_HELD2,
} btn_state_t;

typedef struct {
    btn_state_t state;
    uint32_t mark_ms;
} btn_ctx_t;

static btn_ctx_t btn_front = {.state = ST_IDLE};
static btn_ctx_t btn_side  = {.state = ST_IDLE};

/* ----- front button: single / double click / long press ----------------- */

static void process_front_button(bool pressed, uint32_t now)
{
    switch (btn_front.state) {
    case ST_IDLE:
        if (pressed) {
            btn_front.state = ST_PRESS_DEBOUNCE;
            btn_front.mark_ms = now;
        }
        break;

    case ST_PRESS_DEBOUNCE:
        if (pressed && (now - btn_front.mark_ms >= BTN_DEBOUNCE_MS)) {
            btn_front.state = ST_HELD;
            btn_front.mark_ms = now;
            ESP_LOGD(TAG, "front: held");
        } else if (!pressed) {
            btn_front.state = ST_IDLE;
        }
        break;

    case ST_HELD:
        if (!pressed) {
            uint32_t dur = now - btn_front.mark_ms;
            if (dur < BTN_SHORT_PRESS_MAX) {
                btn_front.state = ST_WAIT_DOUBLE;
                btn_front.mark_ms = now;
                ESP_LOGD(TAG, "front: released, awaiting double-click");
                break;
            }
            btn_front.state = ST_IDLE;
        } else if (now - btn_front.mark_ms >= BTN_LONG_PRESS_MIN) {
            btn_front.state = ST_LONG_PRESS;
            post_event(BTN_EVT_LONG_PRESS_START);
            ESP_LOGD(TAG, "front: long press start");
        }
        break;

    case ST_WAIT_DOUBLE:
        if (pressed) {
            btn_front.state = ST_PRESS2_DEBOUNCE;
            btn_front.mark_ms = now;
        } else if (now - btn_front.mark_ms >= BTN_DOUBLE_CLICK_MAX) {
            post_event(BTN_EVT_SHORT_PRESS);
            ESP_LOGD(TAG, "front: single click");
            btn_front.state = ST_IDLE;
        }
        break;

    case ST_PRESS2_DEBOUNCE:
        if (pressed && (now - btn_front.mark_ms >= BTN_DEBOUNCE_MS)) {
            btn_front.state = ST_HELD2;
            ESP_LOGD(TAG, "front: second press confirmed");
        } else if (!pressed) {
            btn_front.state = ST_WAIT_DOUBLE;
        }
        break;

    case ST_HELD2:
        if (!pressed) {
            post_event(BTN_EVT_FRONT_DOUBLE_CLICK);
            ESP_LOGD(TAG, "front: double click");
            btn_front.state = ST_IDLE;
        }
        break;

    case ST_LONG_PRESS:
        if (!pressed) {
            post_event(BTN_EVT_LONG_PRESS_END);
            ESP_LOGD(TAG, "front: long press end");
            btn_front.state = ST_IDLE;
        }
        break;

    default:
        btn_front.state = ST_IDLE;
        break;
    }
}

/* ----- side button: single / double click / long press ------------------ */

static void process_side_button(bool pressed, uint32_t now)
{
    switch (btn_side.state) {
    case ST_IDLE:
        if (pressed) {
            btn_side.state = ST_PRESS_DEBOUNCE;
            btn_side.mark_ms = now;
        }
        break;

    case ST_PRESS_DEBOUNCE:
        if (pressed && (now - btn_side.mark_ms >= BTN_DEBOUNCE_MS)) {
            btn_side.state = ST_HELD;
            btn_side.mark_ms = now;
            ESP_LOGD(TAG, "side: held");
        } else if (!pressed) {
            btn_side.state = ST_IDLE;
        }
        break;

    case ST_HELD:
        if (!pressed) {
            uint32_t dur = now - btn_side.mark_ms;
            if (dur < BTN_SHORT_PRESS_MAX) {
                btn_side.state = ST_WAIT_DOUBLE;
                btn_side.mark_ms = now;
                ESP_LOGD(TAG, "side: released, awaiting double-click");
            } else {
                btn_side.state = ST_IDLE;
            }
        } else if (now - btn_side.mark_ms >= BTN_LONG_PRESS_MIN) {
            btn_side.state = ST_LONG_PRESS;
            post_event(BTN_EVT_SIDE_LONG_PRESS_START);
            ESP_LOGD(TAG, "side: long press start");
        }
        break;

    case ST_WAIT_DOUBLE:
        if (pressed) {
            btn_side.state = ST_PRESS2_DEBOUNCE;
            btn_side.mark_ms = now;
        } else if (now - btn_side.mark_ms >= BTN_DOUBLE_CLICK_MAX) {
            post_event(BTN_EVT_SINGLE_CLICK);
            ESP_LOGD(TAG, "side: single click");
            btn_side.state = ST_IDLE;
        }
        break;

    case ST_PRESS2_DEBOUNCE:
        if (pressed && (now - btn_side.mark_ms >= BTN_DEBOUNCE_MS)) {
            btn_side.state = ST_HELD2;
            ESP_LOGD(TAG, "side: second press confirmed");
        } else if (!pressed) {
            btn_side.state = ST_WAIT_DOUBLE;
        }
        break;

    case ST_HELD2:
        if (!pressed) {
            post_event(BTN_EVT_DOUBLE_CLICK);
            ESP_LOGD(TAG, "side: double click");
            btn_side.state = ST_IDLE;
        }
        break;

    case ST_LONG_PRESS:
        if (!pressed) {
            post_event(BTN_EVT_SIDE_LONG_PRESS_END);
            ESP_LOGD(TAG, "side: long press end");
            btn_side.state = ST_IDLE;
        }
        break;

    default:
        btn_side.state = ST_IDLE;
        break;
    }
}

/* ----- task function ---------------------------------------------------- */

static void button_task_fn(void *pv)
{
    ESP_LOGI(TAG, "Button task started (prio %d)", uxTaskPriorityGet(NULL));

    while (1) {
        xEventGroupWaitBits(
            btn_event_group,
            BTN_ALL_BITS,
            pdTRUE,
            pdFALSE,
            pdMS_TO_TICKS(10));

        uint32_t now = now_ms();
        process_front_button(gpio_is_pressed(PIN_BTN_FRONT), now);
        process_side_button(gpio_is_pressed(PIN_BTN_SIDE), now);
    }
}

/* ----- public init ------------------------------------------------------ */

void button_task_init(void)
{
    button_event_queue = xQueueCreate(16, sizeof(btn_event_t));
    btn_event_group = xEventGroupCreate();

    gpio_config_t io = {
        .intr_type    = GPIO_INTR_ANYEDGE,
        .mode         = GPIO_MODE_INPUT,
        .pin_bit_mask = (1ULL << PIN_BTN_FRONT) | (1ULL << PIN_BTN_SIDE),
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(PIN_BTN_FRONT, btn_isr_handler, (void *)(uint32_t)PIN_BTN_FRONT);
    gpio_isr_handler_add(PIN_BTN_SIDE,  btn_isr_handler, (void *)(uint32_t)PIN_BTN_SIDE);

    xTaskCreate(button_task_fn, "btn", 3072, NULL, 6, NULL);

    ESP_LOGI(TAG, "Initialized (G11=front, G12=side)");
}
