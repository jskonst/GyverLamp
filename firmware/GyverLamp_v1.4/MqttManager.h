#ifdef USE_MQTT
/*
 * MQTT-клиент лампы (async-mqtt-client). Брокер не зашит в прошивку:
 * хост (DNS-имя или IP), порт, логин и пароль читаются из EEPROM.
 * Пустой хост — MQTT выключен. TLS не используется.
 * Имя брокера резолвится из loop() без блокировки: короткий опрос DNS,
 * экспоненциальная пауза при неудаче, последний удачный IP для переподключений.
 * Чистый IP не резолвится. Discovery и birth публикуются тоже из loop(),
 * по одному пакету за проход, без delay(): если TCP-буфер полон, попытка
 * продолжится на следующем круге. При homeassistant/status = online
 * discovery публикуется снова.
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
static const char HaStatusTopic[]                = "homeassistant/status";

static const uint32_t MQTT_BACKOFF_MIN_MS        = 2000UL;
static const uint32_t MQTT_BACKOFF_MAX_MS        = 60000UL;
static const uint32_t MQTT_DNS_WAIT_MS           = 300UL;
static const uint32_t MQTT_DNS_REFRESH_MS        = 180000UL;
static const uint32_t MQTT_CONNECT_TIMEOUT_MS    = 10000UL;
static const uint32_t MQTT_STATE_ACK_TIMEOUT_MS  = 5000UL;

// Один слот discovery живёт, пока lwIP не отпустил указатели (до disconnect).
// AsyncMqttClient 0.8.2 пишет в TCP без TCP_WRITE_FLAG_COPY.
struct MqttDiscoverySlot
{
  char topic[80];
  char* payload;
  size_t len;
};

// Два буфера состояния: пока нет PUBACK, байты может держать lwIP.
// По таймауту публикуем свежее состояние из другого буфера и не затираем тот, что уже отдан в TCP.
struct MqttStateSlot
{
  char data[MAX_UDP_BUFFER_SIZE];
  uint16_t packetId;
  uint32_t since;
  bool held;
};


class MqttManager
{
  public:
    static uint32_t mqttLastConnectingAttempt;
    static bool enabled;
    static void setupMqtt(AsyncMqttClient* mqttClient, char* lampInputBuffer, SendCurrentDelegate sendCurrentDelegate,
      const char* host, uint16_t port, const char* user, const char* password);
    static void mqttLoop();
    static void onMqttConnect(bool sessionPresent);
    static void onMqttDisconnect(AsyncMqttClientDisconnectReason reason);
    static void onMqttMessage(char *topic, char* payload, AsyncMqttClientMessageProperties properties, size_t len, size_t index, size_t total);
    static uint16_t publish(const char *topic, const char *value, size_t length = 0, uint8_t publishQos = 0);
    static void onMqttPublish(uint16_t packetId);
    static void publishState();
    static void suspendForOta();
    static void resumeAfterOta();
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
    static char* byteToHex(char *out, uint8_t value);
    static bool allocStr(char **str, const char *src);
    static bool allocStr_P(char **str, PGM_P src);
    static bool hostIsNumeric;
    static bool hostIsMdns;
    static IPAddress numericIp;
    static IPAddress lastGoodIp;
    static bool hasLastGoodIp;
    static IPAddress connectedIp;
    static bool hasConnectedIp;
    static uint32_t nextConnectAt;
    static uint32_t connectBackoff;
    static bool mqttConnecting;
    static uint32_t connectStartedAt;
    static uint32_t nextDnsAt;
    static uint32_t dnsBackoff;
    static uint32_t dnsStarted;
    static bool dnsWaiting;
    static WiFiUDP dnsUdp;
    static bool dnsUdpOpen;
    static uint16_t dnsQueryId;
    static uint8_t dnsServerIndex;
    static bool needSubCmnd;
    static bool needSubHa;
    static bool needOnline;
    static bool needDiscovery;
    static bool rediscover;
    static bool linkDown;
    static uint8_t discoveryStep;
    static bool discoveryBuilt;
    static MqttDiscoverySlot discoverySlots[3];
    static MqttStateSlot stateSlots[2];
    static char stateQueued[2][MAX_UDP_BUFFER_SIZE];
    static uint8_t stateQHead;
    static uint8_t stateQCount;
    static bool stateBusy;
    static int8_t stateBusySlot;
    static uint32_t stateBusySince;
    static bool suspended;
    static void serviceDns();
    static void serviceConnect();
    static void serviceOutbound();
    static bool beginDnsQuery();
    static bool pollDns(IPAddress& ip);
    static void closeDns();
    static void noteResolved(const IPAddress& ip);
    static void growBackoff(uint32_t& backoff);
    static void freeDiscovery();
    static bool buildDiscoverySlots();
    static bool publishDiscoveryStep();
    static void enqueueState(const char* text);
    static void flushState();
    static void releaseStateSlots();
    static int pickStateSlot();
    static bool dnsSkipName(const uint8_t* buf, int len, int& pos);
    static bool dnsReadA(const uint8_t* buf, int len, IPAddress& ip);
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
  // Пинг шлётся из tcp_poll примерно на 0.7*keepalive. 15 с на живой лампе не хватало:
  // кадр FastLED глушит прерывания, NTP/DNS занимают loop, модемный сон задерживает пакеты.
  // 30 с → брокер (1.5*keepalive) ждёт около 45 с.
  MqttManager::mqttClient->setKeepAlive(30);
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

  hostIsNumeric = false;
  hostIsMdns = false;
  hasLastGoodIp = false;
  hasConnectedIp = false;
  bool numeric = mqttServer[0] != '\0';
  for (const char* p = mqttServer; *p != '\0'; ++p)
  {
    if ((*p < '0' || *p > '9') && *p != '.')
    {
      numeric = false;
      break;
    }
  }
  if (numeric && numericIp.fromString(mqttServer))
  {
    hostIsNumeric = true;
    lastGoodIp = numericIp;
    hasLastGoodIp = true;
  }
  else
  {
    size_t nameLen = strlen(mqttServer);
    if (nameLen > 0 && mqttServer[nameLen - 1] == '.')
    {
      mqttServer[--nameLen] = '\0';
    }
    if (nameLen >= 6 && strcasecmp(mqttServer + nameLen - 6, ".local") == 0)
    {
      hostIsMdns = true;
    }
  }

  connectBackoff = MQTT_BACKOFF_MIN_MS;
  dnsBackoff = MQTT_BACKOFF_MIN_MS;
  nextConnectAt = 0;
  nextDnsAt = 0;
  dnsWaiting = false;
  dnsUdpOpen = false;
  dnsServerIndex = 0;

  mqttClient->onConnect(onMqttConnect);
  mqttClient->onDisconnect(onMqttDisconnect);
  mqttClient->onMessage(onMqttMessage);
  mqttClient->onPublish(onMqttPublish);
  MqttManager::enabled = mqttServer[0] != '\0';
}

void MqttManager::mqttLoop()
{
  if (suspended || !enabled || mqttClient == NULL || mqttServer == NULL)
  {
    return;
  }

  if (linkDown && !mqttClient->connected())
  {
    freeDiscovery();                                        // pcb уже снят, lwIP не держит payload
    releaseStateSlots();
    stateQHead = 0;
    stateQCount = 0;
    needSubCmnd = false;
    needSubHa = false;
    needOnline = false;
    needDiscovery = false;
    linkDown = false;
  }

  if (!WiFi.isConnected())
  {
    if (dnsWaiting)
    {
      closeDns();
      dnsWaiting = false;
    }
    return;
  }

  if (WiFi.getSleepMode() != WIFI_NONE_SLEEP)
  {
    WiFi.setSleepMode(WIFI_NONE_SLEEP);                     // лампа от сети: модемный сон давал RTT до ~130 мс и душил MQTT
  }

  serviceDns();
  serviceConnect();

  if (!mqttClient->connected())
  {
    return;
  }

  serviceOutbound();
}

void MqttManager::growBackoff(uint32_t& backoff)
{
  if (backoff < MQTT_BACKOFF_MAX_MS)
  {
    backoff *= 2U;
    if (backoff > MQTT_BACKOFF_MAX_MS)
    {
      backoff = MQTT_BACKOFF_MAX_MS;
    }
  }
}

void MqttManager::closeDns()
{
  if (dnsUdpOpen)
  {
    dnsUdp.stop();
    dnsUdpOpen = false;
  }
}

void MqttManager::noteResolved(const IPAddress& ip)
{
  bool changed = !hasLastGoodIp || ip != lastGoodIp;
  lastGoodIp = ip;
  hasLastGoodIp = true;
  dnsBackoff = MQTT_BACKOFF_MIN_MS;

  if (mqttClient->connected())
  {
    nextDnsAt = millis() + MQTT_DNS_REFRESH_MS;
    if (changed && hasConnectedIp && connectedIp != ip)
    {
      mqttClient->disconnect(true);
      connectBackoff = MQTT_BACKOFF_MIN_MS;
      nextConnectAt = millis();
    }
  }
  else
  {
    nextDnsAt = millis() + MQTT_BACKOFF_MIN_MS;
    if (changed)
    {
      if (mqttConnecting)
      {
        mqttConnecting = false;
        mqttClient->disconnect(true);                       // рукопожатие шло на старый IP
      }
      connectBackoff = MQTT_BACKOFF_MIN_MS;
      nextConnectAt = millis();
    }
  }

  #ifdef GENERAL_DEBUG
  LOG.print(F("MQTT DNS "));
  LOG.print(mqttServer);
  LOG.print(F(" -> "));
  LOG.println(ip);
  #endif
}

void MqttManager::serviceDns()
{
  if (hostIsNumeric)
  {
    return;
  }

  if (dnsWaiting)
  {
    IPAddress resolved;
    if (pollDns(resolved))
    {
      closeDns();
      dnsWaiting = false;
      noteResolved(resolved);
      return;
    }
    if (millis() - dnsStarted >= MQTT_DNS_WAIT_MS)
    {
      closeDns();
      dnsWaiting = false;
      // Запасной резолвер ядра. Таймаут 300 мс — верхняя граница блокировки, и только после своего UDP-запроса.
      IPAddress fallback;
      if (WiFi.hostByName(mqttServer, fallback, MQTT_DNS_WAIT_MS) == 1 && (uint32_t)fallback != 0)
      {
        noteResolved(fallback);
        return;
      }
      dnsServerIndex ^= 1U;
      growBackoff(dnsBackoff);
      nextDnsAt = millis() + dnsBackoff;
      #ifdef GENERAL_DEBUG
      LOG.println(F("MQTT DNS: нет ответа"));
      #endif
    }
    return;
  }

  if ((int32_t)(millis() - nextDnsAt) < 0)
  {
    return;
  }
  if (!beginDnsQuery())
  {
    growBackoff(dnsBackoff);
    nextDnsAt = millis() + dnsBackoff;
    return;
  }
  dnsWaiting = true;
  dnsStarted = millis();
}

void MqttManager::serviceConnect()
{
  if (mqttClient->connected())
  {
    mqttConnecting = false;
    return;
  }
  // connected() ложен и на рукопожатии TCP/CONNACK. Повторный connect(), пока SYN
  // ещё в полёте, оставлял второй pcb: close(true) в SYN_SENT не всегда снимал первый.
  if (mqttConnecting)
  {
    if ((uint32_t)(millis() - connectStartedAt) < MQTT_CONNECT_TIMEOUT_MS)
    {
      return;
    }
    mqttConnecting = false;
    mqttClient->disconnect(true);                           // снимет единственный SYN; onMqttDisconnect отложит следующую попытку
    return;
  }
  if ((int32_t)(millis() - nextConnectAt) < 0)
  {
    return;
  }
  if (!hasLastGoodIp)
  {
    return;                                                 // ждём первый успешный DNS, эффекты не блокируем
  }

  #ifdef GENERAL_DEBUG
  LOG.print(F("MQTT подключение к "));
  LOG.print(lastGoodIp);
  LOG.print(':');
  LOG.println(mqttPort);
  #endif

  mqttClient->setServer(lastGoodIp, mqttPort);
  // Флаг до connect(): если рукопожатие синхронно оборвалось, onMqttDisconnect уже снял его.
  mqttConnecting = true;
  connectStartedAt = millis();
  mqttClient->connect();                                    // второй SYN не уйдёт, пока первый pcb ещё жив
}

uint16_t MqttManager::publish(const char *topic, const char *value, size_t length, uint8_t publishQos)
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

    return mqttClient->publish(topic, publishQos, true, value, length);
  }

  return 0;
}

void MqttManager::onMqttConnect(bool sessionPresent)
{
  (void)sessionPresent;
  #ifdef GENERAL_DEBUG
  LOG.println(F("Подключено к MQTT брокеру"));
  #endif
  mqttLastConnectingAttempt = 0;
  mqttConnecting = false;
  connectBackoff = MQTT_BACKOFF_MIN_MS;
  linkDown = false;
  freeDiscovery();
  if (hasLastGoodIp)
  {
    connectedIp = lastGoodIp;
    hasConnectedIp = true;
  }
  // Только флаги. Публикация из callback на ESP8266 вешает стек и watchdog.
  needSubCmnd = true;
  needSubHa = true;
  needOnline = true;
  needDiscovery = true;
  discoveryStep = 0;
  needToPublish = true;
}

void MqttManager::onMqttDisconnect(AsyncMqttClientDisconnectReason reason)
{
  (void)reason;
  linkDown = true;
  hasConnectedIp = false;
  mqttConnecting = false;
  releaseStateSlots();                                      // pcb снят, буферы состояния можно занять снова
  {
    uint32_t wait = connectBackoff;
    growBackoff(connectBackoff);
    nextConnectAt = millis() + wait;
  }
  #ifdef GENERAL_DEBUG
  LOG.println(F("Отключено от MQTT брокера"));
  #endif
}

void MqttManager::onMqttPublish(uint16_t packetId)
{
  for (uint8_t i = 0; i < 2; i++)
  {
    if (stateSlots[i].held && stateSlots[i].packetId == packetId)
    {
      stateSlots[i].held = false;                          // PUBACK: этот буфер lwIP уже отпустил
      if (stateBusySlot == (int8_t)i)
      {
        stateBusy = false;
        stateBusySlot = -1;
      }
      return;
    }
  }
}

void MqttManager::onMqttMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t len, size_t index, size_t total)
{
  (void)properties;
  (void)total;
  if (payload == NULL || index != 0)
  {
    return;                                                 // команды короткие, фрагменты не склеиваем
  }

  if (topic != NULL && strcmp(topic, HaStatusTopic) == 0)
  {
    // Home Assistant шлёт retained "online" при своём старте — discovery повторяем из loop().
    if (len >= 6 && memcmp(payload, MqttOnline, 6) == 0)
    {
      size_t i = 6;
      while (i < len && (payload[i] == '\n' || payload[i] == '\r' || payload[i] == ' ' || payload[i] == '\0'))
      {
        i++;
      }
      if (i == len)
      {
        rediscover = true;
      }
    }
    return;
  }

  if (lampInputBuffer == NULL)
  {
    return;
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

void MqttManager::enqueueState(const char* text)
{
  if (text == NULL || text[0] == '\0')
  {
    return;
  }
  // В очереди держим один актуальный CURR: промежуточные кадры не вытесняют более новый.
  if (strncmp_P(text, PSTR("CURR"), 4) == 0)
  {
    for (uint8_t n = 0; n < stateQCount; n++)
    {
      uint8_t idx = (uint8_t)((stateQHead + n) % 2);
      if (strncmp_P(stateQueued[idx], PSTR("CURR"), 4) == 0)
      {
        strncpy(stateQueued[idx], text, MAX_UDP_BUFFER_SIZE - 1);
        stateQueued[idx][MAX_UDP_BUFFER_SIZE - 1] = '\0';
        return;
      }
    }
  }
  if (stateQCount >= 2)
  {
    uint8_t newest = (uint8_t)((stateQHead + stateQCount - 1) % 2);
    strncpy(stateQueued[newest], text, MAX_UDP_BUFFER_SIZE - 1);
    stateQueued[newest][MAX_UDP_BUFFER_SIZE - 1] = '\0';
    return;
  }
  uint8_t idx = (uint8_t)((stateQHead + stateQCount) % 2);
  strncpy(stateQueued[idx], text, MAX_UDP_BUFFER_SIZE - 1);
  stateQueued[idx][MAX_UDP_BUFFER_SIZE - 1] = '\0';
  stateQCount++;
}

void MqttManager::releaseStateSlots()
{
  stateSlots[0].held = false;
  stateSlots[1].held = false;
  stateBusy = false;
  stateBusySlot = -1;
}

int MqttManager::pickStateSlot()
{
  for (uint8_t i = 0; i < 2; i++)
  {
    if (!stateSlots[i].held)
    {
      return (int)i;
    }
  }
  // Оба буфера ещё числятся отданными в TCP. Берём тот, что старше таймаута PUBACK:
  // на живом соединении сегмент к этому моменту уже подтверждён, более новый не трогаем.
  uint8_t older = ((uint32_t)(millis() - stateSlots[0].since) >= (uint32_t)(millis() - stateSlots[1].since)) ? 0U : 1U;
  if ((uint32_t)(millis() - stateSlots[older].since) < MQTT_STATE_ACK_TIMEOUT_MS)
  {
    return -1;
  }
  stateSlots[older].held = false;
  return (int)older;
}

void MqttManager::flushState()
{
  if (mqttClient == NULL || !mqttClient->connected() || topicOutput == NULL)
  {
    return;
  }

  if (stateBusy && stateBusySlot >= 0 &&
      (uint32_t)(millis() - stateBusySince) >= MQTT_STATE_ACK_TIMEOUT_MS)
  {
    int8_t stalled = stateBusySlot;
    stateBusy = false;                                      // PUBACK не пришёл, TCP при этом жив — не держим очередь вечно
    stateBusySlot = -1;
    // Буфер stalled не переписываем: его ещё может читать lwIP. Свежее состояние уйдёт из другого слота.
    if (stateQCount == 0 && stateSlots[stalled].data[0] != '\0')
    {
      enqueueState(stateSlots[stalled].data);               // повторить последнее, если новее ничего не скопилось
    }
  }

  if (stateBusy || stateQCount == 0)
  {
    return;
  }

  int slot = pickStateSlot();
  if (slot < 0)
  {
    return;
  }

  strncpy(stateSlots[slot].data, stateQueued[stateQHead], MAX_UDP_BUFFER_SIZE - 1);
  stateSlots[slot].data[MAX_UDP_BUFFER_SIZE - 1] = '\0';
  // QoS 1: onMqttPublish с тем же packetId значит, что lwIP отпустил этот слот.
  uint16_t packetId = publish(topicOutput, stateSlots[slot].data, strlen(stateSlots[slot].data), 1);
  if (packetId == 0)
  {
    return;                                                 // очередь не сдвигаем, слот не помечаем занятым
  }
  stateQHead = (uint8_t)((stateQHead + 1) % 2);
  stateQCount--;
  stateSlots[slot].packetId = packetId;
  stateSlots[slot].since = millis();
  stateSlots[slot].held = true;
  stateBusy = true;
  stateBusySlot = (int8_t)slot;
  stateBusySince = stateSlots[slot].since;
}

void MqttManager::suspendForOta()
{
  suspended = true;
  if (mqttClient != NULL && mqttClient->connected() && topicAvailability != NULL)
  {
    mqttClient->publish(topicAvailability, 0, true, MqttOffline, strlen(MqttOffline));
  }
  if (mqttClient != NULL)
  {
    mqttClient->disconnect(true);                           // сокет закрыт, публикаций во время записи flash нет
  }
  releaseStateSlots();
}

void MqttManager::resumeAfterOta()
{
  suspended = false;
  nextConnectAt = millis();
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

  // Копируем до очистки mqttBuffer: publish() не копирует байты, их держит lwIP до TCP ACK.
  enqueueState(mqttBuffer);
  bool isCurr = strncmp_P(mqttBuffer, PSTR("CURR"), 4) == 0;
  mqttBuffer[0] = '\0';
  if (!isCurr && sendCurrentDelegate != NULL)
  {
    sendCurrentDelegate(mqttBuffer);
    enqueueState(mqttBuffer);
    mqttBuffer[0] = '\0';
  }
  flushState();

  if (lampInputBuffer == NULL || lampInputBuffer[0] == '\0')
  {
    needToPublish = false;
  }
}

bool MqttManager::beginDnsQuery()
{
  closeDns();
  if (mqttServer == NULL || mqttServer[0] == '\0')
  {
    return false;
  }

  uint8_t query[128];
  dnsQueryId = (uint16_t)(micros() & 0xFFFF);
  if (dnsQueryId == 0)
  {
    dnsQueryId = 1;
  }
  memset(query, 0, sizeof(query));
  query[0] = (uint8_t)(dnsQueryId >> 8);
  query[1] = (uint8_t)(dnsQueryId & 0xFF);
  query[2] = hostIsMdns ? 0x00 : 0x01;                      // mDNS без RD, unicast — с рекурсией
  query[5] = 0x01;

  int pos = 12;
  const char* label = mqttServer;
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
      return false;
    }
  }
  query[pos++] = 0;
  query[pos++] = 0;
  query[pos++] = 1;                                         // A
  query[pos++] = 0;
  query[pos++] = 1;                                         // IN

  if (hostIsMdns)
  {
    IPAddress group(224, 0, 0, 251);
    if (dnsUdp.beginMulticast(WiFi.localIP(), group, 5353) != 1)
    {
      return false;
    }
    dnsUdpOpen = true;
    if (!dnsUdp.beginPacket(group, 5353) || dnsUdp.write(query, pos) != (size_t)pos || !dnsUdp.endPacket())
    {
      closeDns();
      return false;
    }
    return true;
  }

  IPAddress dns = WiFi.dnsIP(dnsServerIndex);
  if ((uint32_t)dns == 0)
  {
    dnsServerIndex ^= 1U;
    dns = WiFi.dnsIP(dnsServerIndex);
  }
  if ((uint32_t)dns == 0)
  {
    return false;
  }
  if (!dnsUdp.begin(41553) && !dnsUdp.begin(41554))
  {
    return false;
  }
  dnsUdpOpen = true;
  if (!dnsUdp.beginPacket(dns, 53) || dnsUdp.write(query, pos) != (size_t)pos || !dnsUdp.endPacket())
  {
    closeDns();
    return false;
  }
  return true;
}

bool MqttManager::pollDns(IPAddress& ip)
{
  int packetLen = dnsUdp.parsePacket();
  if (packetLen <= 0)
  {
    return false;
  }

  uint8_t* buf = (uint8_t*)malloc(512);
  if (buf == NULL)
  {
    char dump[32];
    while (dnsUdp.read(dump, sizeof(dump)) > 0) {}
    return false;
  }
  int n = dnsUdp.read(buf, 512);
  bool ok = n >= 12
    && buf[0] == (uint8_t)(dnsQueryId >> 8)
    && buf[1] == (uint8_t)(dnsQueryId & 0xFF)
    && dnsReadA(buf, n, ip);
  free(buf);
  return ok;
}

void MqttManager::serviceOutbound()
{
  if (rediscover)
  {
    rediscover = false;
    // Буферы не освобождаем и не переписываем: прошлый publish может ещё лежать в TCP.
    discoveryStep = 0;
    needDiscovery = true;
  }

  if (needSubCmnd)
  {
    if (topicInput == NULL || mqttClient->subscribe(topicInput, 1) == 0)
    {
      return;
    }
    needSubCmnd = false;
  }
  if (needSubHa)
  {
    if (mqttClient->subscribe(HaStatusTopic, 0) == 0)
    {
      return;
    }
    needSubHa = false;
  }
  if (needOnline)
  {
    // MqttOnline и topicAvailability не меняются за время сессии — указатели можно отдавать lwIP.
    if (topicAvailability == NULL || !publish(topicAvailability, MqttOnline))
    {
      return;                                               // TCP-буфер полон — следующий loop()
    }
    needOnline = false;
  }
  if (needDiscovery)
  {
    if (!publishDiscoveryStep())
    {
      return;                                               // один discovery за проход; буфер слота не переиспользуется
    }
  }
  if (needToPublish)
  {
    publishState();
  }
  else
  {
    flushState();
  }
}

void MqttManager::freeDiscovery()
{
  for (uint8_t i = 0; i < 3; i++)
  {
    if (discoverySlots[i].payload != NULL)
    {
      free(discoverySlots[i].payload);
      discoverySlots[i].payload = NULL;
    }
    discoverySlots[i].len = 0;
    discoverySlots[i].topic[0] = '\0';
  }
  discoveryBuilt = false;
  discoveryStep = 0;
}

bool MqttManager::buildDiscoverySlots()
{
  if (discoveryBuilt)
  {
    return true;
  }
  if (clientId == NULL || strlen(clientId) < 16)
  {
    return false;
  }

  static const char fmtLight[] PROGMEM = "homeassistant/light/%s/config";
  static const char fmtSpeed[] PROGMEM = "homeassistant/number/%s_speed/config";
  static const char fmtScale[] PROGMEM = "homeassistant/number/%s_scale/config";
  PGM_P fmts[3] = { fmtLight, fmtSpeed, fmtScale };
  PGM_P payloads[3] = { HA_LIGHT_CONFIG, HA_SPEED_CONFIG, HA_SCALE_CONFIG };
  const char* hex = clientId + strlen_P(MqttClientIdPrefix);

  for (uint8_t i = 0; i < 3; i++)
  {
    snprintf_P(discoverySlots[i].topic, sizeof(discoverySlots[i].topic), fmts[i], clientId);
    size_t len = strlen_P(payloads[i]);
    if (len == 0 || len > 2900)
    {
      freeDiscovery();
      return false;
    }
    char* buf = (char*)malloc(len + 1);
    if (buf == NULL)
    {
      freeDiscovery();
      return false;
    }
    memcpy_P(buf, payloads[i], len + 1);
    for (char* p = buf; (p = strstr(p, "XXXXXXXX")) != NULL; p += 8)
    {
      memcpy(p, hex, 8);
    }
    discoverySlots[i].payload = buf;
    discoverySlots[i].len = len;
  }
  discoveryBuilt = true;
  return true;
}

bool MqttManager::publishDiscoveryStep()
{
  if (!needDiscovery)
  {
    return true;
  }
  if (!buildDiscoverySlots())
  {
    return false;
  }
  if (discoveryStep >= 3)
  {
    needDiscovery = false;
    return true;
  }
  MqttDiscoverySlot& slot = discoverySlots[discoveryStep];
  if (slot.payload == NULL || !publish(slot.topic, slot.payload, slot.len))
  {
    return false;                                           // слот не трогаем: либо ещё не ушёл, либо его держит lwIP
  }
  discoveryStep++;
  if (discoveryStep >= 3)
  {
    needDiscovery = false;
  }
  return true;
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
