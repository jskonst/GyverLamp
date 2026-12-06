#ifdef USE_NTP

// Синхронизация не блокирует loop(): DNS и ответ NTP опрашиваются между кадрами.
// После неудачи пауза 30 с, затем удваивается до 5 минут. Успех — раз в NTP_INTERVAL.
#define NTP_BACKOFF_MIN_MS    (30UL * 1000UL)
#define NTP_BACKOFF_MAX_MS    (5UL * 60UL * 1000UL)
#define NTP_DNS_WAIT_MS       (1000UL)
#define NTP_REPLY_WAIT_MS     (2000UL)

enum NtpPhase : uint8_t { NtpIdle, NtpDns, NtpReply };

IPAddress ntpServerIp = {0, 0, 0, 0};
static NtpPhase ntpPhase = NtpIdle;
static uint32_t ntpNextAt = 0;
static uint32_t ntpBackoff = NTP_BACKOFF_MIN_MS;
static uint32_t ntpPhaseAt = 0;
static WiFiUDP ntpDnsUdp;
static bool ntpDnsOpen = false;
static uint16_t ntpDnsId = 0;
static uint8_t ntpDnsServer = 0;
static CHSV dawnColor = CHSV(0, 0, 0);                                    // цвет "рассвета"
static CHSV dawnColorMinus1 = CHSV(0, 0, 0);                              // для большей плавности назначаем каждый новый цвет только 1/10 всех диодов; каждая следующая 1/10 часть будет "оставать" на 1 шаг
static CHSV dawnColorMinus2 = CHSV(0, 0, 0);
static CHSV dawnColorMinus3 = CHSV(0, 0, 0);
static CHSV dawnColorMinus4 = CHSV(0, 0, 0);
static CHSV dawnColorMinus5 = CHSV(0, 0, 0);
static uint8_t dawnCounter = 0;                                           // счётчик первых 10 шагов будильника


static bool ntpDnsSkip(const uint8_t* buf, int len, int& pos)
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
      if (pos + 1 >= len) return false;
      pos += 2;
      return true;
    }
    if ((lab & 0xC0) != 0 || pos + 1 + lab > len) return false;
    pos += 1 + lab;
    hops++;
  }
  return false;
}

static bool ntpDnsReadA(const uint8_t* buf, int len, IPAddress& ip)
{
  if (len < 12) return false;
  uint16_t flags = ((uint16_t)buf[2] << 8) | buf[3];
  if ((flags & 0x8000) == 0 || (flags & 0x000F) != 0) return false;
  uint16_t questions = ((uint16_t)buf[4] << 8) | buf[5];
  uint16_t answers = ((uint16_t)buf[6] << 8) | buf[7];
  int pos = 12;
  for (uint16_t i = 0; i < questions; i++)
  {
    if (!ntpDnsSkip(buf, len, pos) || pos + 4 > len) return false;
    pos += 4;
  }
  for (uint16_t i = 0; i < answers; i++)
  {
    if (!ntpDnsSkip(buf, len, pos) || pos + 10 > len) return false;
    uint16_t typ = ((uint16_t)buf[pos] << 8) | buf[pos + 1];
    uint16_t rdlen = ((uint16_t)buf[pos + 8] << 8) | buf[pos + 9];
    pos += 10;
    if (pos + rdlen > len) return false;
    if (typ == 1 && rdlen == 4)
    {
      ip = IPAddress(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]);
      return true;
    }
    pos += rdlen;
  }
  return false;
}

static void ntpDnsClose()
{
  if (ntpDnsOpen)
  {
    ntpDnsUdp.stop();
    ntpDnsOpen = false;
  }
}

static void ntpFail()
{
  ntpDnsClose();
  ntpPhase = NtpIdle;
  ntpNextAt = millis() + ntpBackoff;
  if (ntpBackoff < NTP_BACKOFF_MAX_MS)
  {
    ntpBackoff *= 2UL;
    if (ntpBackoff > NTP_BACKOFF_MAX_MS) ntpBackoff = NTP_BACKOFF_MAX_MS;
  }
  #ifdef GENERAL_DEBUG
  LOG.println(F("NTP: повтор позже"));
  #endif
}

static bool ntpStartDns()
{
  ntpDnsClose();
  uint8_t query[96];
  ntpDnsId = (uint16_t)(micros() & 0xFFFF);
  if (ntpDnsId == 0) ntpDnsId = 1;
  memset(query, 0, sizeof(query));
  query[0] = (uint8_t)(ntpDnsId >> 8);
  query[1] = (uint8_t)(ntpDnsId & 0xFF);
  query[2] = 0x01;
  query[5] = 0x01;
  int pos = 12;
  const char* label = NTP_ADDRESS;
  while (*label != '\0')
  {
    const char* dot = strchr(label, '.');
    int labLen = dot != NULL ? (int)(dot - label) : (int)strlen(label);
    if (labLen <= 0 || labLen > 63 || pos + 1 + labLen >= (int)sizeof(query) - 5) return false;
    query[pos++] = (uint8_t)labLen;
    memcpy(query + pos, label, labLen);
    pos += labLen;
    if (dot == NULL) break;
    label = dot + 1;
    if (*label == '\0') return false;
  }
  query[pos++] = 0;
  query[pos++] = 0;
  query[pos++] = 1;
  query[pos++] = 0;
  query[pos++] = 1;

  IPAddress dns = WiFi.dnsIP(ntpDnsServer);
  if ((uint32_t)dns == 0)
  {
    ntpDnsServer ^= 1U;
    dns = WiFi.dnsIP(ntpDnsServer);
  }
  if ((uint32_t)dns == 0) return false;
  if (!ntpDnsUdp.begin(41555) && !ntpDnsUdp.begin(41556)) return false;
  ntpDnsOpen = true;
  if (!ntpDnsUdp.beginPacket(dns, 53) || ntpDnsUdp.write(query, pos) != (size_t)pos || !ntpDnsUdp.endPacket())
  {
    ntpDnsClose();
    return false;
  }
  return true;
}

static bool ntpPollDns(IPAddress& ip)
{
  int packetLen = ntpDnsUdp.parsePacket();
  if (packetLen <= 0) return false;
  uint8_t* buf = (uint8_t*)malloc(512);
  if (buf == NULL)
  {
    char dump[32];
    while (ntpDnsUdp.read(dump, sizeof(dump)) > 0) {}
    return false;
  }
  int n = ntpDnsUdp.read(buf, 512);
  bool ok = n >= 12
    && buf[0] == (uint8_t)(ntpDnsId >> 8)
    && buf[1] == (uint8_t)(ntpDnsId & 0xFF)
    && ntpDnsReadA(buf, n, ip);
  free(buf);
  return ok;
}

static void ntpService()
{
  if (WiFi.status() != WL_CONNECTED) return;

  if (ntpPhase == NtpDns)
  {
    IPAddress ip;
    if (ntpPollDns(ip))
    {
      ntpDnsClose();
      ntpServerIp = ip;
      ntpServerAddressResolved = true;
      timeClient.setPoolServerIP(ip);
      if (!timeClient.sendRequest())
      {
        ntpFail();
        return;
      }
      ntpPhase = NtpReply;
      ntpPhaseAt = millis();
      return;
    }
    if (millis() - ntpPhaseAt >= NTP_DNS_WAIT_MS)
    {
      ntpDnsServer ^= 1U;
      ntpFail();
    }
    return;
  }

  if (ntpPhase == NtpReply)
  {
    int got = timeClient.pollResponse();
    if (got == 1)
    {
      timeSynched = true;
      ntpPhase = NtpIdle;
      ntpBackoff = NTP_BACKOFF_MIN_MS;
      ntpNextAt = millis() + NTP_INTERVAL;
      #ifdef GENERAL_DEBUG
      LOG.println(F("NTP: время синхронизировано"));
      #endif
      return;
    }
    if (got < 0 || millis() - ntpPhaseAt >= NTP_REPLY_WAIT_MS)
    {
      ntpFail();
    }
    return;
  }

  if ((int32_t)(millis() - ntpNextAt) < 0) return;
  if (!ntpStartDns())
  {
    ntpFail();
    return;
  }
  ntpPhase = NtpDns;
  ntpPhaseAt = millis();
}

void timeTick()
{
  if (espMode == 1U)
  {
    ntpService();                                                         // каждый проход loop(), без delay()
    if (timeTimer.isReady())
    {
      if (!timeSynched)                                                   // будильник только после первой синхронизации
      {
        return;
      }

      time_t currentLocalTime = localTimeZone.toLocal(timeClient.getEpochTime());
      uint8_t thisDay = dayOfWeek(currentLocalTime);
      if (thisDay == 1) thisDay = 8;                                      // в библиотеке Time воскресенье - это 1; приводим к диапазону [0..6], где воскресенье - это 6
      thisDay -= 2;
      thisTime = hour(currentLocalTime) * 60 + minute(currentLocalTime);
      uint32_t thisFullTime = hour(currentLocalTime) * 3600 + minute(currentLocalTime) * 60 + second(currentLocalTime);

      printTime(thisTime, false, ONflag);                                 // проверка текущего времени и его вывод (если заказан и если текущее время соответстует заказанному расписанию вывода)

      // проверка рассвета
      if (alarms[thisDay].State &&                                                                                          // день будильника
          thisTime >= (uint16_t)constrain(alarms[thisDay].Time - pgm_read_byte(&dawnOffsets[dawnMode]), 0, (24 * 60)) &&    // позже начала
          thisTime < (alarms[thisDay].Time + DAWN_TIMEOUT))                                                                 // раньше конца + минута
      {
        if (!manualOff)                                                   // будильник не был выключен вручную (из приложения или кнопкой)
        {
          // величина рассвета 0-255
          int32_t dawnPosition = 255 * ((float)(thisFullTime - (alarms[thisDay].Time - pgm_read_byte(&dawnOffsets[dawnMode])) * 60) / (pgm_read_byte(&dawnOffsets[dawnMode]) * 60));
          dawnPosition = constrain(dawnPosition, 0, 255);
          dawnColorMinus5 = dawnCounter > 4 ? dawnColorMinus4 : dawnColorMinus5;
          dawnColorMinus4 = dawnCounter > 3 ? dawnColorMinus3 : dawnColorMinus4;
          dawnColorMinus3 = dawnCounter > 2 ? dawnColorMinus2 : dawnColorMinus3;
          dawnColorMinus2 = dawnCounter > 1 ? dawnColorMinus1 : dawnColorMinus2;
          dawnColorMinus1 = dawnCounter > 0 ? dawnColor : dawnColorMinus1;
          dawnColor = CHSV(map(dawnPosition, 0, 255, 10, 35),
                           map(dawnPosition, 0, 255, 255, 170),
                           map(dawnPosition, 0, 255, 10, DAWN_BRIGHT));
          dawnCounter++;
          // fill_solid(leds, NUM_LEDS, dawnColor);
          for (uint16_t i = 0U; i < NUM_LEDS; i++)
          {
            if (i % 6 == 0) leds[i] = dawnColor;                          // 1я 1/10 диодов: цвет текущего шага
            if (i % 6 == 1) leds[i] = dawnColorMinus1;                    // 2я 1/10 диодов: -1 шаг
            if (i % 6 == 2) leds[i] = dawnColorMinus2;                    // 3я 1/10 диодов: -2 шага
            if (i % 6 == 3) leds[i] = dawnColorMinus3;                    // 3я 1/10 диодов: -3 шага
            if (i % 6 == 4) leds[i] = dawnColorMinus4;                    // 3я 1/10 диодов: -4 шага
            if (i % 6 == 5) leds[i] = dawnColorMinus5;                    // 3я 1/10 диодов: -5 шагов
          }
          FastLED.setBrightness(255);
          delay(1);
          FastLED.show();
          dawnFlag = true;
        }

        #if defined(ALARM_PIN) && defined(ALARM_LEVEL)                    // установка сигнала в пин, управляющий будильником
        if (thisTime == alarms[thisDay].Time)                             // установка, только в минуту, на которую заведён будильник
        {
          digitalWrite(ALARM_PIN, manualOff ? !ALARM_LEVEL : ALARM_LEVEL);// установка сигнала в зависимости от того, был ли отключен будильник вручную
        }
        #endif

        #if defined(MOSFET_PIN) && defined(MOSFET_LEVEL)                  // установка сигнала в пин, управляющий MOSFET транзистором, матрица должна быть включена на время работы будильника
        digitalWrite(MOSFET_PIN, MOSFET_LEVEL);
        #endif
      }
      else
      {
        // не время будильника (ещё не начался или закончился по времени)
        if (dawnFlag)
        {
          dawnFlag = false;
          FastLED.clear();
          delay(2);
          FastLED.show();
          changePower();                                                  // выключение матрицы или установка яркости текущего эффекта в засисимости от того, была ли включена лампа до срабатывания будильника
        }
        manualOff = false;
        dawnColorMinus1 = CHSV(0, 0, 0);
        dawnColorMinus2 = CHSV(0, 0, 0);
        dawnColorMinus3 = CHSV(0, 0, 0);
        dawnColorMinus4 = CHSV(0, 0, 0);
        dawnColorMinus5 = CHSV(0, 0, 0);
        dawnCounter = 0;

        #if defined(ALARM_PIN) && defined(ALARM_LEVEL)                    // установка сигнала в пин, управляющий будильником
        digitalWrite(ALARM_PIN, !ALARM_LEVEL);
        #endif

        #if defined(MOSFET_PIN) && defined(MOSFET_LEVEL)                  // установка сигнала в пин, управляющий MOSFET транзистором, соответственно состоянию вкл/выкл матрицы
        digitalWrite(MOSFET_PIN, ONflag ? MOSFET_LEVEL : !MOSFET_LEVEL);
        #endif
      }
    }
  }
}

void getFormattedTime(char *buf)
{
  time_t currentLocalTime = localTimeZone.toLocal(timeClient.getEpochTime());
  sprintf_P(buf, PSTR("%02u:%02u:%02u"), hour(currentLocalTime), minute(currentLocalTime), second(currentLocalTime));
}
#endif
