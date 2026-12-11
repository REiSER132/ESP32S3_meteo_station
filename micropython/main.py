import json
import network
import time
from machine import Pin, I2C
from umqtt.simple import MQTTClient

try:
    from neopixel import NeoPixel
except ImportError:
    NeoPixel = None

import ahtx0
import bmp280
import ssd1306

try:
    import secrets
except ImportError:
    raise RuntimeError(
        "Missing secrets.py! Copy secrets.example.py to secrets.py and fill in your Wi-Fi/MQTT settings."
    )


# --- НАСТРОЙКИ ЖЕЛЕЗА (ESP32-S3) ---
I2C_ID = 0
I2C_SCL_PIN = 9
I2C_SDA_PIN = 8
I2C_FREQ = 1_000_000  # 1 MHz — максимум для максимально плавных анимаций на OLED

OLED_WIDTH = 128
OLED_HEIGHT = 64
OLED_ADDR = 0x3C
BMP_ADDR = 0x77

NP_PIN = 48  # Бортовой NeoPixel на ESP32-S3 (None, если светодиод отсутствует)
NP_NUM = 1

# --- ТАЙМИНГИ И ПОРОГИ ---
SENSOR_INTERVAL_MS = 10_000      # Опрос датчиков и отправка в MQTT (10 сек)
RECONNECT_INTERVAL_MS = 30_000   # Пауза между попытками реконнекта Wi-Fi / MQTT (30 сек)
ANIMATION_INTERVAL_S = 1         # Частота обновления анимации на OLED (1 сек)
PRESSURE_HISTORY_SIZE = 5        # Окно для расчёта дельты давления (~50 сек)

TEMP_HOT = 28.0
TEMP_COLD = 18.0
HUM_DRY = 30.0
PRESSURE_DELTA_ALERT = 2.0       # Скачок давления в hPa


# --- ИНИЦИАЛИЗАЦИЯ ЖЕЛЕЗА ---
i2c = I2C(I2C_ID, scl=Pin(I2C_SCL_PIN), sda=Pin(I2C_SDA_PIN), freq=I2C_FREQ)
time.sleep(0.5)

oled = None
sensor_aht = None
sensor_bmp = None
np = None

try:
    oled = ssd1306.SSD1306_I2C(OLED_WIDTH, OLED_HEIGHT, i2c, addr=OLED_ADDR)
    print("OLED: OK")
except Exception as e:
    print("OLED Fail:", e)

try:
    sensor_aht = ahtx0.AHT20(i2c)
    print("AHT20: OK")
except Exception as e:
    print("AHT20 Fail:", e)

try:
    sensor_bmp = bmp280.BMP280(i2c, addr=BMP_ADDR)
    print("BMP280: OK")
except Exception as e:
    print("BMP280 Fail:", e)

if NP_PIN is not None and NeoPixel is not None:
    try:
        np = NeoPixel(Pin(NP_PIN), NP_NUM)
        print("NeoPixel: OK")
    except Exception as e:
        print("NeoPixel Fail:", e)


# --- СЕТЬ И MQTT ---
wlan = network.WLAN(network.STA_IF)
wlan.active(True)


def connect_wifi(blocking=True, timeout_s=10):
    if wlan.isconnected():
        return True

    try:
        wlan.connect(secrets.WIFI_SSID, secrets.WIFI_PASS)
    except OSError as e:
        # Иногда ESP32 бросает OSError, если подключение уже в процессе
        print("WiFi connect notice:", e)

    if not blocking:
        return False

    deadline = time.ticks_add(time.ticks_ms(), timeout_s * 1000)
    while not wlan.isconnected() and time.ticks_diff(deadline, time.ticks_ms()) > 0:
        time.sleep(0.5)

    connected = wlan.isconnected()
    print("WiFi Status:", connected, wlan.ifconfig()[0] if connected else "")
    return connected


def create_mqtt_client():
    return MQTTClient(
        client_id=secrets.MQTT_CLIENT_ID,
        server=secrets.MQTT_BROKER,
        port=getattr(secrets, "MQTT_PORT", 1883),
        user=getattr(secrets, "MQTT_USER", None),
        password=getattr(secrets, "MQTT_PASS", None),
        keepalive=60,
    )


def connect_mqtt(client):
    if not wlan.isconnected():
        return False
    try:
        client.connect()
        print("MQTT: OK")
        return True
    except Exception as e:
        print("MQTT Fail:", e)
        return False


def safe_disconnect_mqtt(client):
    try:
        client.disconnect()
    except Exception:
        pass


# --- ИНДИКАЦИЯ И ИНТЕРФЕЙС ---
def update_rgb(t, h, delta_p, mqtt_ok):
    if not np:
        return

    if not mqtt_ok:
        np[0] = (15, 5, 0)      # Оранжевый — нет связи
    elif t is not None and t >= TEMP_HOT:
        np[0] = (20, 0, 0)      # Красный — жарко
    elif t is not None and t <= TEMP_COLD:
        np[0] = (0, 0, 20)      # Синий — холодно
    elif h is not None and h <= HUM_DRY:
        np[0] = (15, 15, 0)     # Жёлтый — сухо
    elif delta_p is not None and abs(delta_p) > PRESSURE_DELTA_ALERT:
        np[0] = (10, 0, 15)     # Фиолетовый — скачок давления
    else:
        np[0] = (0, 0, 0)       # Всё норм — не светим

    np.write()


def update_oled(t, h, p, mqtt_ok, frame):
    if not oled:
        return

    oled.fill(0)

    # ЛОГИКА АНИМЕ-ИНТЕРФЕЙСА (V3)
    if not mqtt_ok:
        faces = [" (T_T) ", " (;_;) "]
        mood = " Baka.. "
        action = " *weep*"
    elif t is not None and t >= TEMP_HOT:
        faces = ["(x_x;) ", "(+_+)  "]
        mood = " Atsui! "
        action = " *melt*"
    elif t is not None and t <= TEMP_COLD:
        faces = ["(>_< ) ", "( >_<) "]
        mood = " Samui~ "
        action = " *brrr*"
    else:
        faces = ["(=^w^=)", "(=-w-=)"]
        mood = " Senpai"
        actions = [" *purr*", " *meow*"]
        action = actions[frame]

    # ЛЕВАЯ ПАНЕЛЬ (Анимация и статус)
    oled.text(faces[frame], 0, 10, 1)
    oled.text(mood, 0, 28, 1)
    oled.text(action, 0, 46, 1)

    # РАЗДЕЛИТЕЛЬ (58px)
    oled.vline(58, 0, 64, 1)

    # ПРАВАЯ ПАНЕЛЬ (Телеметрия)
    oled.fill_rect(60, 0, 68, 12, 1)
    oled.text("S.A.R.A.", 62, 2, 0)

    t_str = "T:{:.1f}".format(t) if t is not None else "T:--.-"
    h_str = "H:{:.0f}%".format(h) if h is not None else "H:--%"
    p_str = "P:{:.0f}".format(p) if p is not None else "P:----"

    oled.text(t_str, 62, 16, 1)
    oled.text(h_str, 62, 28, 1)
    oled.text(p_str, 62, 40, 1)

    oled.hline(60, 52, 68, 1)
    if mqtt_ok:
        wifi_icons = ["WIFI:V", "WIFI:v"]
        oled.text(wifi_icons[frame], 62, 56, 1)
    else:
        oled.text("WIFI:X", 62, 56, 1)

    oled.show()


def read_sensors():
    t = None
    h = None
    p_hpa = None

    if sensor_aht:
        try:
            t = sensor_aht.temperature
            h = sensor_aht.relative_humidity
        except Exception as e:
            print("AHT20 read error:", e)

    if sensor_bmp:
        try:
            p_hpa = sensor_bmp.pressure / 100.0  # Перевод из Па в гПа (hPa)
        except Exception as e:
            print("BMP280 read error:", e)

    return t, h, p_hpa


# --- ГЛАВНЫЙ ЦИКЛ ---
def main_loop():
    connect_wifi(blocking=True, timeout_s=10)
    client = create_mqtt_client()
    mqtt_ok = connect_mqtt(client)

    t, h, p_hpa, delta_p = None, None, None, 0.0
    p_history = []
    last_sensor_update = None
    last_reconnect_attempt = time.ticks_ms()
    frame = 0

    while True:
        try:
            current_ms = time.ticks_ms()

            # Авто-реконнект Wi-Fi и MQTT без блокировки анимации
            if not wlan.isconnected():
                mqtt_ok = False

            if not mqtt_ok and time.ticks_diff(current_ms, last_reconnect_attempt) >= RECONNECT_INTERVAL_MS:
                last_reconnect_attempt = current_ms
                if not wlan.isconnected():
                    print("Reconnecting WiFi...")
                    connect_wifi(blocking=False)
                else:
                    print("Reconnecting MQTT...")
                    safe_disconnect_mqtt(client)
                    client = create_mqtt_client()
                    mqtt_ok = connect_mqtt(client)

            # Обновление данных с датчиков и отправка в MQTT
            if (
                last_sensor_update is None
                or time.ticks_diff(current_ms, last_sensor_update) >= SENSOR_INTERVAL_MS
            ):
                t, h, p_hpa = read_sensors()

                if p_hpa is not None:
                    p_history.append(p_hpa)
                    if len(p_history) > PRESSURE_HISTORY_SIZE:
                        p_history.pop(0)
                    delta_p = p_hpa - p_history[0] if len(p_history) > 1 else 0.0
                else:
                    delta_p = 0.0

                if mqtt_ok:
                    payload = {}
                    if t is not None:
                        payload["t"] = round(t, 1)
                    if h is not None:
                        payload["h"] = round(h, 1)
                    if p_hpa is not None:
                        payload["p"] = round(p_hpa, 1)
                        payload["dp"] = round(delta_p, 1)

                    if payload:
                        try:
                            client.publish(secrets.MQTT_TOPIC, json.dumps(payload))
                        except Exception as e:
                            print("MQTT publish error:", e)
                            safe_disconnect_mqtt(client)
                            mqtt_ok = False

                update_rgb(t, h, delta_p, mqtt_ok)
                last_sensor_update = current_ms

            # Обновление анимации на OLED
            frame = (frame + 1) % 2
            update_oled(t, h, p_hpa, mqtt_ok, frame)

        except Exception as e:
            print("Loop error:", e)

        time.sleep(ANIMATION_INTERVAL_S)


if __name__ == "__main__":
    main_loop()
