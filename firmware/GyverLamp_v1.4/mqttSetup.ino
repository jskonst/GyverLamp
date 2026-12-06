#include "Constants.h"

#if USE_MQTT

// Повторный ввод MQTT без сброса прошивки:
//   http://<ip-лампы>/  — страница (только режим Wi-Fi клиента)
//   восемь быстрых касаний — снова портал WiFiManager (и в режиме точки доступа)

ESP8266WebServer* mqttHttp = NULL;

static const char MQTT_PAGE_HEAD[] PROGMEM =
  "<!DOCTYPE html><html><head><meta charset=utf-8>"
  "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
  "<title>GyverLamp MQTT</title></head><body>"
  "<h3>MQTT и OTA</h3>"
  "<p>Хост — DNS-имя или IP. Пустой хост выключает MQTT. Порт по умолчанию 1883. TLS нет: "
  "лампа ходит на брокер по обычному MQTT и заново резолвит имя при каждом подключении.</p>"
  "<p>Пароль OTA включает прошивку по Wi-Fi (имя LedLamp- и chip id, порт 8266). "
  "Пустое поле OTA выключает. Пароль в прошивку не зашит.</p>"
  "<p>Идентификатор: <b>LedLamp_";

static const char MQTT_PAGE_FORM[] PROGMEM =
  "</b></p>"
  "<form method=POST action=/mqtt>"
  "Брокер<br><input name=host maxlength=63 value=\"";

static const char MQTT_PAGE_PORT[] PROGMEM =
  "\"><br>Порт<br><input name=port maxlength=5 value=\"";

static const char MQTT_PAGE_USER[] PROGMEM =
  "\"><br>Пользователь<br><input name=user maxlength=32 value=\"";

static const char MQTT_PAGE_PASS[] PROGMEM =
  "\"><br>Пароль<br><input name=pass maxlength=40 type=password value=\"";

static const char MQTT_PAGE_OTA[] PROGMEM =
  "\"><br>Пароль OTA<br><input name=ota maxlength=40 type=password value=\"";

static const char MQTT_PAGE_TAIL[] PROGMEM =
  "\"><br><br><button type=submit>Сохранить и перезагрузить</button></form>"
  "<p>Восемь быстрых касаний кнопки снова открывают портал Wi-Fi (сеть LedLamp, пароль 31415926). "
  "После сохранения или через 5 минут лампа перезагружается. Кнопка срабатывает и если её заблокировали из приложения.</p>"
  "</body></html>";


size_t mqttAppendRaw(char* dst, size_t cap, size_t pos, const char* src)
{
  if (src == NULL)
  {
    return pos;
  }
  while (*src != '\0' && pos + 1 < cap)
  {
    dst[pos++] = *src++;
  }
  dst[pos] = '\0';
  return pos;
}

size_t mqttAppendP(char* dst, size_t cap, size_t pos, PGM_P src)
{
  char c;
  while ((c = (char)pgm_read_byte(src++)) != '\0' && pos + 1 < cap)
  {
    dst[pos++] = c;
  }
  dst[pos] = '\0';
  return pos;
}

size_t mqttAppendEscaped(char* dst, size_t cap, size_t pos, const char* src)
{
  while (src != NULL && *src != '\0' && pos + 6 < cap)
  {
    const char* rep = NULL;
    char one[2];
    one[0] = *src;
    one[1] = '\0';
    if (*src == '&') rep = "&amp;";
    else if (*src == '<') rep = "&lt;";
    else if (*src == '>') rep = "&gt;";
    else if (*src == '"') rep = "&quot;";
    else if (*src == '\'') rep = "&#39;";
    if (rep != NULL)
    {
      pos = mqttAppendRaw(dst, cap, pos, rep);
    }
    else
    {
      pos = mqttAppendRaw(dst, cap, pos, one);
    }
    src++;
  }
  return pos;
}

void handleMqttPage()
{
  if (mqttHttp == NULL)
  {
    return;
  }

  MqttCredentials cfg;
  EepromManager::LoadMqtt(&cfg);
  char portBuf[8];
  char chip[9];
  char otaPass[OTA_PASS_LEN + 1];
  snprintf_P(portBuf, sizeof(portBuf), PSTR("%u"), cfg.port);
  snprintf_P(chip, sizeof(chip), PSTR("%08X"), ESP.getChipId());
  EepromManager::LoadOtaPassword(otaPass, sizeof(otaPass));

  const size_t cap = 2560;
  char* page = (char*)malloc(cap);
  if (page == NULL)
  {
    mqttHttp->send_P(500, PSTR("text/plain"), PSTR("no mem"));
    return;
  }
  page[0] = '\0';
  size_t n = 0;
  n = mqttAppendP(page, cap, n, MQTT_PAGE_HEAD);
  n = mqttAppendRaw(page, cap, n, chip);
  n = mqttAppendP(page, cap, n, MQTT_PAGE_FORM);
  n = mqttAppendEscaped(page, cap, n, cfg.host);
  n = mqttAppendP(page, cap, n, MQTT_PAGE_PORT);
  n = mqttAppendRaw(page, cap, n, portBuf);
  n = mqttAppendP(page, cap, n, MQTT_PAGE_USER);
  n = mqttAppendEscaped(page, cap, n, cfg.user);
  n = mqttAppendP(page, cap, n, MQTT_PAGE_PASS);
  n = mqttAppendEscaped(page, cap, n, cfg.pass);
  n = mqttAppendP(page, cap, n, MQTT_PAGE_OTA);
  n = mqttAppendEscaped(page, cap, n, otaPass);
  n = mqttAppendP(page, cap, n, MQTT_PAGE_TAIL);
  (void)n;

  mqttHttp->send(200, "text/html", page);
  free(page);
}

void handleMqttSave()
{
  if (mqttHttp == NULL)
  {
    return;
  }

  MqttCredentials cfg;
  memset(&cfg, 0, sizeof(cfg));
  mqttHttp->arg("host").toCharArray(cfg.host, sizeof(cfg.host));
  mqttHttp->arg("user").toCharArray(cfg.user, sizeof(cfg.user));
  mqttHttp->arg("pass").toCharArray(cfg.pass, sizeof(cfg.pass));
  long port = mqttHttp->arg("port").toInt();
  if (port < 1 || port > 65535L)
  {
    port = 1883L;
  }
  cfg.port = (uint16_t)port;
  EepromManager::SaveMqtt(&cfg);
  char otaPass[OTA_PASS_LEN + 1];
  mqttHttp->arg("ota").toCharArray(otaPass, sizeof(otaPass));
  EepromManager::SaveOtaPassword(otaPass);

  mqttHttp->send_P(200, PSTR("text/html"), PSTR("<meta charset=utf-8><p>Сохранено. Лампа перезагружается.</p>"));
  delay(300);
  ESP.restart();
}

void startMqttHttp()
{
  if (mqttHttp != NULL || espMode != 1U)
  {
    return;
  }
  mqttHttp = new ESP8266WebServer(ESP_HTTP_PORT);
  if (mqttHttp == NULL)
  {
    return;
  }
  mqttHttp->on("/", HTTP_GET, handleMqttPage);
  mqttHttp->on("/mqtt", HTTP_GET, handleMqttPage);
  mqttHttp->on("/mqtt", HTTP_POST, handleMqttSave);
  mqttHttp->begin();
}

void handleMqttHttp()
{
  if (mqttHttp != NULL)
  {
    mqttHttp->handleClient();
  }
}

void stopMqttHttp()
{
  if (mqttHttp != NULL)
  {
    mqttHttp->stop();
    delete mqttHttp;
    mqttHttp = NULL;
  }
}

void reopenConfigPortal()
{
  stopMqttHttp();
  wifiServer.stop();
  showWarning(CRGB::Yellow, 1500U, 300U);                  // жёлтые вспышки — открыт портал настройки
  CaptivePortalManager::refreshFromEeprom();
  wifiManager.setConfigPortalTimeout(ESP_CONF_TIMEOUT);
  #ifdef GENERAL_DEBUG
  LOG.println(F("Портал Wi-Fi/MQTT. После выхода лампа перезагрузится"));
  #endif
  wifiManager.startConfigPortal(AP_NAME, AP_PASS);
  ESP.restart();
}

void mqttSuspendForOta()
{
  MqttManager::suspendForOta();
}

void mqttResumeAfterOta()
{
  MqttManager::resumeAfterOta();
}

#endif
