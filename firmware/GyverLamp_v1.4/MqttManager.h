#ifdef USE_MQTT
/*
 * MQTT-клиент лампы (async-mqtt-client). Брокер не зашит в прошивку:
 * хост (DNS-имя или IP), порт, логин и пароль читаются из EEPROM.
 * Пустой хост — MQTT выключен. TLS не используется.
 * Хост резолвится заново при каждой попытке подключения (свой DNS-запрос,
 * без кэша lwIP), чтобы смена A-записи подхватывалась на реконнекте.
 *
 * Совместимость с приложением:
 *   подписка  LedLamp/LedLamp_<ChipId>/cmnd
 *   публикация LedLamp/LedLamp_<ChipId>/state   (retain)
 * Дополнительно:
 *   LedLamp/LedLamp_<ChipId>/availability       online / offline (retain, LWT)
 *   homeassistant/light/LedLamp_<ChipId>/config
 *   homeassistant/number/LedLamp_<ChipId>_speed/config
 *   homeassistant/number/LedLamp_<ChipId>_scale/config
 * Команды cmnd — те же, что у UDP; несколько простых команд в одном
 * payload разбирает processInputBuffer() слева направо.
 */

#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <AsyncMqttClient.h>
#include "pgmspace.h"
#include "Constants.h"
#include "Types.h"
#include "HaDiscovery.h"

static const char TopicBase[]           PROGMEM = "LedLamp";
static const char TopicCmnd[]           PROGMEM = "cmnd";
static const char TopicState[]          PROGMEM = "state";
static const char TopicAvailability[]   PROGMEM = "availability";
static const char MqttClientIdPrefix[]  PROGMEM = "LedLamp_";
static const char MqttOnline[]                   = "online";
static const char MqttOffline[]                  = "offline";


class MqttManager
{
  public:
    static uint32_t mqttLastConnectingAttempt;
    static bool enabled;
    static void setupMqtt(AsyncMqttClient* mqttClient, char* lampInputBuffer, SendCurrentDelegate sendCurrentDelegate,
      const char* host, uint16_t port, const char* user, const char* password);
    static void mqttConnect();
    static void onMqttConnect(bool sessionPresent);
    static void onMqttDisconnect(AsyncMqttClientDisconnectReason reason);
    static void onMqttMessage(char *topic, char* payload, AsyncMqttClientMessageProperties properties, size_t len, size_t index, size_t total);
    static bool publish(const char *topic, const char *value, size_t length = 0);
    static void publishState();
    static bool needToPublish;
    static char mqttBuffer[MAX_UDP_BUFFER_SIZE];
  private:
    static char* mqttServer;
    static uint16_t mqttPort;
    static char* mqttUser;
    static char* mqttPassword;
    static char* topicInput;
    static char* topicOutput;
    static char* topicAvailability;
    static char* clientId;
    static char* lampInputBuffer;
    static AsyncMqttClient* mqttClient;
    static const uint8_t qos = 0U;
    static const uint32_t connectionTimeout = MQTT_RECONNECT_TIME * 1000U;
    static char* byteToHex(char *out, uint8_t value);
    static bool allocStr(char **str, const char *src);
    static bool allocStr_P(char **str, PGM_P src);
    static bool resolveBroker(const char* host, IPAddress& ip);
    static bool queryDns(const IPAddress& dnsServer, const char* host, IPAddress& ip);
    static bool dnsSkipName(const uint8_t* buf, int len, int& pos);
    static bool dnsReadA(const uint8_t* buf, int len, IPAddress& ip);
    static void publishDiscovery();
    static bool publishWithChip(const char* topic, PGM_P payload);
    static SendCurrentDelegate sendCurrentDelegate;
};


void MqttManager::setupMqtt(AsyncMqttClient* mqttClient, char* lampInputBuffer, SendCurrentDelegate sendCurrentDelegate,
  const char* host, uint16_t port, const char* user, const char* password)
{
  MqttManager::enabled = false;
  if (mqttClient == NULL || host == NULL || host[0] == '\0')
  {
    return;
  }

  allocStr(&MqttManager::mqttServer, host);
  allocStr(&MqttManager::mqttUser, user);
  allocStr(&MqttManager::mqttPassword, password);
  MqttManager::mqttPort = port == 0 ? 1883U : port;

  MqttManager::mqttClient = mqttClient;
  MqttManager::lampInputBuffer = lampInputBuffer;
  MqttManager::sendCurrentDelegate = sendCurrentDelegate;

  char clientIdBuf[sizeof(MqttClientIdPrefix) + 8];
  strcpy_P(clientIdBuf, MqttClientIdPrefix);
  uint32_t chipId = ESP.getChipId();
  for (uint8_t i = 0; i < 4; ++i)
  {
    byteToHex(&clientIdBuf[i * 2 + sizeof(MqttClientIdPrefix) - 1], chipId >> ((3 - i) * 8));
  }
  allocStr(&clientId, clientIdBuf);
  MqttManager::mqttClient->setClientId(clientId);
  MqttManager::mqttClient->setKeepAlive(15);
  MqttManager::mqttClient->setCleanSession(true);

  if (MqttManager::mqttUser != NULL)
  {
    MqttManager::mqttClient->setCredentials(MqttManager::mqttUser, MqttManager::mqttPassword != NULL ? MqttManager::mqttPassword : "");
  }

  uint8_t topicLength = sizeof(TopicBase) + 1 + strlen(clientId) + 1 + sizeof(TopicCmnd) + 1;
  topicInput = (char*)malloc(topicLength);
  sprintf_P(topicInput, PSTR("%s/%s/%s"), TopicBase, clientId, TopicCmnd);

  topicLength = sizeof(TopicBase) + 1 + strlen(clientId) + 1 + sizeof(TopicState) + 1;
  topicOutput = (char*)malloc(topicLength);
  sprintf_P(topicOutput, PSTR("%s/%s/%s"), TopicBase, clientId, TopicState);

  topicLength = sizeof(TopicBase) + 1 + strlen(clientId) + 1 + sizeof(TopicAvailability) + 1;
  topicAvailability = (char*)malloc(topicLength);
  sprintf_P(topicAvailability, PSTR("%s/%s/%s"), TopicBase, clientId, TopicAvailability);

  // LWT: брокер опубликует offline, если лампа пропадёт без DISCONNECT. Указатели живут всё время работы.
  MqttManager::mqttClient->setWill(topicAvailability, qos, true, MqttOffline);

  #ifdef GENERAL_DEBUG
  LOG.printf_P(PSTR("MQTT брокер: %s:%u\n"), MqttManager::mqttServer, MqttManager::mqttPort);
  LOG.printf_P(PSTR("MQTT команды: %s\n"), topicInput);
  LOG.printf_P(PSTR("MQTT состояние: %s\n"), topicOutput);
  LOG.printf_P(PSTR("MQTT доступность: %s\n"), topicAvailability);
  #endif

  mqttClient->onConnect(onMqttConnect);
  mqttClient->onDisconnect(onMqttDisconnect);
  mqttClient->onMessage(onMqttMessage);
  MqttManager::enabled = true;
}

void MqttManager::mqttConnect()
{
  if (!enabled || mqttClient == NULL || mqttServer == NULL || mqttServer[0] == '\0')
  {
    return;
  }
  if (mqttClient->connected())
  {
    return;
  }
  if (mqttLastConnectingAttempt && (millis() - mqttLastConnectingAttempt < connectionTimeout))
  {
    return;
  }
  mqttLastConnectingAttempt = millis();

  IPAddress ip;
  if (!resolveBroker(mqttServer, ip))
  {
    #ifdef GENERAL_DEBUG
    LOG.print(F("MQTT: не удалось разрешить \""));
    LOG.print(mqttServer);
    LOG.println('"');
    #endif
    return;
  }

  #ifdef GENERAL_DEBUG
  LOG.print(F("MQTT подключение к \""));
  LOG.print(mqttServer);
  LOG.print(F("\" ("));
  LOG.print(ip);
  LOG.print(':');
  LOG.print(mqttPort);
  LOG.println(F(")..."));
  #endif

  // IP только на эту попытку. Следующий реконнект снова вызовет resolveBroker().
  mqttClient->setServer(ip, mqttPort);
  mqttClient->disconnect();
  mqttClient->connect();
}

bool MqttManager::publish(const char *topic, const char *value, size_t length)
{
  if (mqttClient != NULL && mqttClient->connected() && topic != NULL && value != NULL)
  {
    if (length == 0)
    {
      length = strlen(value);
    }

    #ifdef GENERAL_DEBUG
    if (length < 180)
    {
      LOG.print(F("Отправлено MQTT: топик \""));
      LOG.print(topic);
      LOG.print(F("\", значение \""));
      LOG.print(value);
      LOG.println('"');
    }
    else
    {
      LOG.print(F("Отправлено MQTT: топик \""));
      LOG.print(topic);
      LOG.print(F("\", байт "));
      LOG.println(length);
    }
    #endif

    return mqttClient->publish(topic, qos, true, value, length) != 0;
  }

  return false;
}

void MqttManager::onMqttConnect(bool sessionPresent)
{
  (void)sessionPresent;
  #ifdef GENERAL_DEBUG
  LOG.println(F("Подключено к MQTT брокеру"));
  #endif
  mqttLastConnectingAttempt = 0;

  mqttClient->subscribe(topicInput, 1);
  publish(topicAvailability, MqttOnline);
  publishDiscovery();
  needToPublish = true;                                     // актуальное CURR уйдёт из loop()
}

void MqttManager::onMqttDisconnect(AsyncMqttClientDisconnectReason reason)
{
  (void)reason;
  #ifdef GENERAL_DEBUG
  LOG.println(F("Отключено от MQTT брокера"));
  #endif
}

void MqttManager::onMqttMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t len, size_t index, size_t total)
{
  (void)properties;
  (void)total;
  if (payload == NULL || lampInputBuffer == NULL || index != 0)
  {
    return;                                                 // команды короткие, фрагменты не склеиваем
  }

  size_t n = len;
  if (n >= MAX_UDP_BUFFER_SIZE)
  {
    n = MAX_UDP_BUFFER_SIZE - 1;
  }
  memcpy(lampInputBuffer, payload, n);
  lampInputBuffer[n] = '\0';
  needToPublish = true;

  #ifdef GENERAL_DEBUG
  LOG.print(F("Получено MQTT: топик \""));
  LOG.print(topic);
  LOG.print(F("\", значение \""));
  LOG.print(lampInputBuffer);
  LOG.println('"');
  #endif
}

void MqttManager::publishState()
{
  if (!enabled || mqttClient == NULL || !mqttClient->connected() || topicOutput == NULL)
  {
    return;                                                 // флаг needToPublish не сбрасываем — повторим после connect
  }

  if (mqttBuffer[0] == '\0')
  {
    if (sendCurrentDelegate != NULL)
    {
      sendCurrentDelegate(mqttBuffer);
    }
  }

  if (mqttBuffer[0] == '\0')
  {
    return;
  }

  if (!publish(topicOutput, mqttBuffer))
  {
    return;
  }

  // ALMS/TMR/FAV тоже уходят в state. Следом публикуем CURR, чтобы retained-состояние
  // для Home Assistant не зависало на ответе, который шаблон света игнорирует.
  bool isCurr = strncmp_P(mqttBuffer, PSTR("CURR"), 4) == 0;
  mqttBuffer[0] = '\0';
  if (!isCurr && sendCurrentDelegate != NULL)
  {
    sendCurrentDelegate(mqttBuffer);
    if (mqttBuffer[0] != '\0' && !publish(topicOutput, mqttBuffer))
    {
      return;
    }
    mqttBuffer[0] = '\0';
  }

  if (lampInputBuffer == NULL || lampInputBuffer[0] == '\0')
  {
    needToPublish = false;
  }
}

bool MqttManager::resolveBroker(const char* host, IPAddress& ip)
{
  if (host == NULL || host[0] == '\0')
  {
    return false;
  }

  bool numeric = true;
  for (const char* p = host; *p != '\0'; ++p)
  {
    if ((*p < '0' || *p > '9') && *p != '.')
    {
      numeric = false;
      break;
    }
  }
  if (numeric && ip.fromString(host))
  {
    return true;
  }

  char name[80];
  strncpy(name, host, sizeof(name) - 1);
  name[sizeof(name) - 1] = '\0';
  size_t nameLen = strlen(name);
  if (nameLen > 0 && name[nameLen - 1] == '.')
  {
    name[--nameLen] = '\0';
  }
  if (name[0] == '\0')
  {
    return false;
  }

  // Имена .local — mDNS, их не отдаёт unicast DNS роутера.
  if (nameLen >= 6 && strcasecmp(name + nameLen - 6, ".local") == 0)
  {
    return WiFi.hostByName(name, ip) == 1;
  }

  IPAddress dns = WiFi.dnsIP();
  if ((uint32_t)dns != 0 && queryDns(dns, name, ip))
  {
    return true;
  }
  dns = WiFi.dnsIP(1);
  if ((uint32_t)dns != 0 && queryDns(dns, name, ip))
  {
    return true;
  }
  return false;
}

bool MqttManager::queryDns(const IPAddress& dnsServer, const char* host, IPAddress& ip)
{
  uint8_t query[128];
  uint16_t qid = (uint16_t)(micros() & 0xFFFF);
  if (qid == 0)
  {
    qid = 1;
  }
  memset(query, 0, sizeof(query));
  query[0] = (uint8_t)(qid >> 8);
  query[1] = (uint8_t)(qid & 0xFF);
  query[2] = 0x01;                                          // RD: рекурсия на резолвере роутера
  query[5] = 0x01;                                          // один вопрос

  int pos = 12;
  const char* label = host;
  while (*label != '\0')
  {
    const char* dot = strchr(label, '.');
    int labLen = dot != NULL ? (int)(dot - label) : (int)strlen(label);
    if (labLen <= 0 || labLen > 63 || pos + 1 + labLen >= (int)sizeof(query) - 5)
    {
      return false;
    }
    query[pos++] = (uint8_t)labLen;
    memcpy(query + pos, label, labLen);
    pos += labLen;
    if (dot == NULL)
    {
      break;
    }
    label = dot + 1;
    if (*label == '\0')
    {
      return false;                                        // пустая метка
    }
  }
  query[pos++] = 0;
  query[pos++] = 0;
  query[pos++] = 1;                                         // QTYPE A
  query[pos++] = 0;
  query[pos++] = 1;                                         // QCLASS IN
  int queryLen = pos;

  WiFiUDP dnsUdp;
  if (!dnsUdp.begin(41553) && !dnsUdp.begin(41554))
  {
    return false;
  }
  if (!dnsUdp.beginPacket(dnsServer, 53) || dnsUdp.write(query, queryLen) != (size_t)queryLen || !dnsUdp.endPacket())
  {
    dnsUdp.stop();
    return false;
  }

  uint8_t* buf = (uint8_t*)malloc(512);
  if (buf == NULL)
  {
    dnsUdp.stop();
    return false;
  }

  bool ok = false;
  uint32_t started = millis();
  while (millis() - started < 1500UL)
  {
    ESP.wdtFeed();
    int packetLen = dnsUdp.parsePacket();
    if (packetLen <= 0)
    {
      delay(1);
      continue;
    }
    int n = dnsUdp.read(buf, 512);
    if (n >= 12 && buf[0] == query[0] && buf[1] == query[1] && dnsReadA(buf, n, ip))
    {
      ok = true;
      break;
    }
  }

  free(buf);
  dnsUdp.stop();
  return ok;
}

bool MqttManager::dnsSkipName(const uint8_t* buf, int len, int& pos)
{
  uint8_t hops = 0;
  while (pos < len && hops < 20)
  {
    uint8_t lab = buf[pos];
    if (lab == 0)
    {
      pos++;
      return true;
    }
    if ((lab & 0xC0) == 0xC0)
    {
      if (pos + 1 >= len)
      {
        return false;
      }
      pos += 2;
      return true;
    }
    if ((lab & 0xC0) != 0 || pos + 1 + lab > len)
    {
      return false;
    }
    pos += 1 + lab;
    hops++;
  }
  return false;
}

bool MqttManager::dnsReadA(const uint8_t* buf, int len, IPAddress& ip)
{
  if (len < 12)
  {
    return false;
  }
  uint16_t flags = ((uint16_t)buf[2] << 8) | buf[3];
  if ((flags & 0x8000) == 0 || (flags & 0x000F) != 0)
  {
    return false;                                           // не ответ, либо rcode != NOERROR
  }
  uint16_t questions = ((uint16_t)buf[4] << 8) | buf[5];
  uint16_t answers = ((uint16_t)buf[6] << 8) | buf[7];
  int pos = 12;
  for (uint16_t i = 0; i < questions; i++)
  {
    if (!dnsSkipName(buf, len, pos) || pos + 4 > len)
    {
      return false;
    }
    pos += 4;
  }
  for (uint16_t i = 0; i < answers; i++)
  {
    if (!dnsSkipName(buf, len, pos) || pos + 10 > len)
    {
      return false;
    }
    uint16_t typ = ((uint16_t)buf[pos] << 8) | buf[pos + 1];
    uint16_t rdlen = ((uint16_t)buf[pos + 8] << 8) | buf[pos + 9];
    pos += 10;
    if (pos + rdlen > len)
    {
      return false;
    }
    if (typ == 1 && rdlen == 4)
    {
      ip = IPAddress(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]);
      return true;
    }
    pos += rdlen;
  }
  return false;
}

void MqttManager::publishDiscovery()
{
  if (clientId == NULL)
  {
    return;
  }
  char topic[72];
  snprintf_P(topic, sizeof(topic), PSTR("homeassistant/light/%s/config"), clientId);
  publishWithChip(topic, HA_LIGHT_CONFIG);
  snprintf_P(topic, sizeof(topic), PSTR("homeassistant/number/%s_speed/config"), clientId);
  publishWithChip(topic, HA_SPEED_CONFIG);
  snprintf_P(topic, sizeof(topic), PSTR("homeassistant/number/%s_scale/config"), clientId);
  publishWithChip(topic, HA_SCALE_CONFIG);
}

bool MqttManager::publishWithChip(const char* topic, PGM_P payload)
{
  size_t len = strlen_P(payload);
  if (len == 0 || len > 2900 || clientId == NULL || strlen(clientId) < 16)
  {
    return false;
  }
  char* buf = (char*)malloc(len + 1);
  if (buf == NULL)
  {
    #ifdef GENERAL_DEBUG
    LOG.println(F("MQTT: нет памяти для discovery"));
    #endif
    return false;
  }
  memcpy_P(buf, payload, len + 1);
  const char* hex = clientId + strlen_P(MqttClientIdPrefix);
  for (char* p = buf; (p = strstr(p, "XXXXXXXX")) != NULL; p += 8)
  {
    memcpy(p, hex, 8);
  }

  bool ok = false;
  for (uint8_t attempt = 0; attempt < 40 && !ok; attempt++)
  {
    ok = publish(topic, buf, len);
    if (!ok)
    {
      delay(25);
      ESP.wdtFeed();
    }
  }
  free(buf);

  #ifdef GENERAL_DEBUG
  if (!ok)
  {
    LOG.print(F("MQTT: не отправлен discovery "));
    LOG.println(topic);
  }
  #endif
  return ok;
}

char* MqttManager::byteToHex(char *out, uint8_t value)
{
  uint8_t b;

  b = value >> 4;
  if (b < 10)
  {
    out[0] = '0' + b;
  }
  else
  {
    out[0] = 'A' + (b - 10);
  }
  b = value & 0x0F;
  if (b < 10)
  {
    out[1] = '0' + b;
  }
  else
  {
    out[1] = 'A' + (b - 10);
  }
  out[2] = '\0';

  return out;
}

bool MqttManager::allocStr(char **str, const char *src)
{
  if (src && *src)
  {
    if (*str)
    {
      void *ptr = realloc(*str, strlen(src) + 1);

      if (!ptr)
      {
        return false;
      }
      *str = (char*)ptr;
    }
    else
    {
      *str = (char*)malloc(strlen(src) + 1);
      if (!*str)
      {
        return false;
      }
    }
    strcpy(*str, src);
  }
  else
  {
    if (*str)
    {
      free(*str);
      *str = NULL;
    }
  }

  return true;
}

bool MqttManager::allocStr_P(char **str, PGM_P src)
{
  if (src && pgm_read_byte(src))
  {
    if (*str)
    {
      void *ptr = realloc(*str, strlen_P(src) + 1);

      if (!ptr)
      {
        return false;
      }
      *str = (char*)ptr;
    }
    else
    {
      *str = (char*)malloc(strlen_P(src) + 1);
      if (!*str)
      {
        return false;
      }
    }
    strcpy_P(*str, src);
  }
  else
  {
    if (*str)
    {
      free(*str);
      *str = NULL;
    }
  }

  return true;
}

#endif
