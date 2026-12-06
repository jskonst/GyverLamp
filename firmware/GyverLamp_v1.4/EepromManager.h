#pragma once

/*
 * Схема использования EEPROM памяти:
 * Используются адреса:
 * Начало    Длина    Описание
 *                    массив alarm
 * 0         1        будильник пн вкл/выкл
 * 1-2       2        будильник пн время в минутах от начала суток (0 - 1440), 2 байта
 * 3         1        будильник вт вкл/выкл
 * 4-5       2        будильник вт время в минутах от начала суток (0 - 1440), 2 байта
 * 6         1        будильник ср вкл/выкл
 * 7-8       2        будильник ср время в минутах от начала суток (0 - 1440), 2 байта
 * 9         1        будильник чт вкл/выкл
 * 10-11     2        будильник чт время в минутах от начала суток (0 - 1440), 2 байта
 * 12        1        будильник пт вкл/выкл
 * 13-14     2        будильник пт время в минутах от начала суток (0 - 1440), 2 байта
 * 15        1        будильник сб вкл/выкл
 * 16-17     2        будильник сб время в минутах от начала суток (0 - 1440), 2 байта
 * 18        1        будильник вс вкл/выкл
 * 19-20     2        будильник вс время в минутах от начала суток (0 - 1440), 2 байта
 *                    массив modes
 * 21-23     3        режим №1:  яркость, скорость, масштаб (по одному байту)
 * 24-26     3        режим №2:  яркость, скорость, масштаб (по одному байту)
 * 27-29     3        режим №3:  яркость, скорость, масштаб (по одному байту)
 * 30-32     3        режим №4:  яркость, скорость, масштаб (по одному байту)
 * 33-35     3        режим №5:  яркость, скорость, масштаб (по одному байту)
 * 36-38     3        режим №6:  яркость, скорость, масштаб (по одному байту)
 * 39-41     3        режим №7:  яркость, скорость, масштаб (по одному байту)
 * 42-44     3        режим №8:  яркость, скорость, масштаб (по одному байту)
 * 45-47     3        режим №9:  яркость, скорость, масштаб (по одному байту)
 * 48-50     3        режим №10: яркость, скорость, масштаб (по одному байту)
 * 51-53     3        режим №11: яркость, скорость, масштаб (по одному байту)
 * 54-56     3        режим №12: яркость, скорость, масштаб (по одному байту)
 * 57-59     3        режим №13: яркость, скорость, масштаб (по одному байту)
 * 60-62     3        режим №14: яркость, скорость, масштаб (по одному байту)
 * 63-65     3        режим №15: яркость, скорость, масштаб (по одному байту)
 * 66-68     3        режим №16: яркость, скорость, масштаб (по одному байту)
 * 69-71     3        режим №17: яркость, скорость, масштаб (по одному байту)
 * 72-74     3        режим №18: яркость, скорость, масштаб (по одному байту)
 * 75-77     3        режим №19: яркость, скорость, масштаб (по одному байту)
 * 78-80     3        режим №20: яркость, скорость, масштаб (по одному байту)
 * 81-83     3        режим №21: яркость, скорость, масштаб (по одному байту)
 * 84-86     3        режим №22: яркость, скорость, масштаб (по одному байту)
 * 87-89     3        режим №23: яркость, скорость, масштаб (по одному байту)
 * 90-92     3        режим №24: яркость, скорость, масштаб (по одному байту)
 * 93-95     3        режим №25: яркость, скорость, масштаб (по одному байту)
 *
 * 111-141   31       настройки режима избранных эффектов (вкл/выкл - 1 байт; интервал - 2 байта; разброс - 2 байта; инициализировать вкл/выкл - 1 байт; вкл/выкл каждого эффекта - 25 (MODE_AMOUNT) байт; вкл/выкл не хранится в EEPROM)
 * 
 * 195       1        признак "кнопка разблокирована"
 * 196       1        рабочий режим лампы (ESP_MODE)
 * 197       1        состояние лампы (вкл/выкл)
 * 198       1        признак первого запуска (определяет необходимость первоначальной записи всех хранимых настроек)
 * 199       1        время до "рассвета" (dawnMode)
 * 200       1        текущий режим (currentMode)
 *
 * 256       1        magic настроек MQTT (EEPROM_MQTT_MAGIC). Нет magic — MQTT выключен
 * 257-258   2        порт MQTT, uint16 LE (0 хранится как 1883 при чтении)
 * 259-322   64       хост брокера, строка с нулём на конце (пусто = MQTT выкл.)
 * 323-355   33       пользователь MQTT
 * 356-396   41       пароль MQTT
 *
 * 397       1        magic пароля OTA (EEPROM_OTA_MAGIC). Нет magic — пароль не задан, OTA не слушает
 * 398-438   41       пароль OTA, строка с нулём на конце (пусто = OTA выкл.). В исходниках пароля нет
 *
 * Не используются адреса:
 * 96-110    15       резерв, можно добавить ещё 5 эффектов
 * 142-194   53       если добавить ещё 5 эффектов, начальный адрес неиспользуемой памяти сдвинется с 142 на 147
 * 201-255   55       резерв между прежней раскладкой и блоком MQTT
 * 439-511   73       резерв после пароля OTA
*/

#include <EEPROM.h>
#include "Types.h"
#define EEPROM_TOTAL_BYTES_USED              (201U)         // общий размер прежней раскладки (без блока MQTT)
#define EEPROM_SIZE                          (512U)         // сколько байт отдаём EEPROM.begin (блок MQTT лежит с адреса 256)
#define EEPROM_ALARM_START_ADDRESS           (0U)           // начальный адрес в EEPROM памяти для записи настроек будильников
#define EEPROM_MODES_START_ADDRESS           (21U)          // начальный адрес в EEPROM памяти для записи настроек эффектов (яркость, скорость, масштаб)
#define EEPROM_FAVORITES_START_ADDRESS       (111U)         // начальный адрес в EEPROM памяти для записи настроек режима избранных эффектов
#define EEPROM_ESP_BUTTON_ENABLED_ADDRESS    (195U)         // адрес в EEPROM памяти для записи признака разблокированной кнопки
#define EEPROM_ESP_MODE                      (196U)         // адрес в EEPROM памяти для записи режима работы модуля ESP (точка доступа/WiFi клиент)
#define EEPROM_LAMP_ON_ADDRESS               (197U)         // адрес в EEPROM памяти для записи состояния лампы (вкл/выкл)
#define EEPROM_FIRST_RUN_ADDRESS             (198U)         // адрес в EEPROM памяти для записи признака первого запуска (определяет необходимость первоначальной записи всех хранимых настроек)
#define EEPROM_DAWN_MODE_ADDRESS             (199U)         // адрес в EEPROM памяти для записи времени до "рассвета"
#define EEPROM_CURRENT_MODE_ADDRESS          (200U)         // адрес в EEPROM памяти для записи номера текущего эффекта лампы

#define EEPROM_ALARM_STRUCT_SIZE             (3U)           // 1 байт - вкл/выкл; 2 байта - время от начала суток в минутах (0 - 1440)
#define EEPROM_MODE_STRUCT_SIZE              (3U)           // 1 байт - яркость; 1 байт - скорость; 1 байт - масштаб

#define EEPROM_FIRST_RUN_MARK                (24U)          // счисло-метка, если ещё не записно в EEPROM_FIRST_RUN_ADDRESS, значит нужно проинициализировать EEPROM и записать все первоначальные настройки
#define EEPROM_WRITE_DELAY                   (30000UL)      // отсрочка записи в EEPROM после последнего изменения хранимых настроек, позволяет уменьшить количество операций записи в EEPROM

#define MQTT_HOST_LEN                        (63U)
#define MQTT_USER_LEN                        (32U)
#define MQTT_PASS_LEN                        (40U)
#define EEPROM_MQTT_ADDRESS                  (256U)
#define EEPROM_MQTT_MAGIC                    (0xA5)
#define EEPROM_MQTT_PORT_ADDRESS             (EEPROM_MQTT_ADDRESS + 1U)
#define EEPROM_MQTT_HOST_ADDRESS             (EEPROM_MQTT_ADDRESS + 3U)
#define EEPROM_MQTT_USER_ADDRESS             (EEPROM_MQTT_HOST_ADDRESS + MQTT_HOST_LEN + 1U)
#define EEPROM_MQTT_PASS_ADDRESS             (EEPROM_MQTT_USER_ADDRESS + MQTT_USER_LEN + 1U)

#define OTA_PASS_LEN                         (40U)
#define EEPROM_OTA_ADDRESS                   (397U)         // сразу после пароля MQTT (256..396), старые адреса не сдвигаются
#define EEPROM_OTA_MAGIC                     (0xA6)
#define EEPROM_OTA_PASS_ADDRESS              (EEPROM_OTA_ADDRESS + 1U)

static_assert(EEPROM_OTA_PASS_ADDRESS + OTA_PASS_LEN + 1 <= EEPROM_SIZE, "OTA password exceeds EEPROM");

struct MqttCredentials
{
  char host[MQTT_HOST_LEN + 1];
  uint16_t port;
  char user[MQTT_USER_LEN + 1];
  char pass[MQTT_PASS_LEN + 1];
};


class EepromManager
{
  public:
    static void InitEepromSettings(ModeType modes[], AlarmType alarms[], uint8_t* espMode, bool* onFlag, uint8_t* dawnMode, int8_t* currentMode, bool* buttonEnabled,
      void (*readFavoritesSettings)(), void (*saveFavoritesSettings)())
    {
      // записываем в EEPROM начальное состояние настроек, если их там ещё нет
      EEPROM.begin(EEPROM_SIZE);
      delay(50);

      if (EEPROM.read(EEPROM_FIRST_RUN_ADDRESS) != EEPROM_FIRST_RUN_MARK)
      {
        EEPROM.write(EEPROM_FIRST_RUN_ADDRESS, EEPROM_FIRST_RUN_MARK);
        EEPROM.commit();

        for (uint8_t i = 0; i < MODE_AMOUNT; i++)
        {
          EEPROM.put(EEPROM_MODES_START_ADDRESS + EEPROM_ALARM_STRUCT_SIZE * i, modes[i]);
          EEPROM.commit();
        }

        for (uint8_t i = 0; i < 7; i++)
        {
          EEPROM.write(EEPROM_ALARM_START_ADDRESS + EEPROM_ALARM_STRUCT_SIZE * i, alarms[i].State);
          WriteUint16(EEPROM_ALARM_START_ADDRESS + EEPROM_ALARM_STRUCT_SIZE * i + 1, alarms[i].Time);
          EEPROM.commit();
        }

        EEPROM.write(EEPROM_ESP_MODE, ESP_MODE);
        EEPROM.write(EEPROM_LAMP_ON_ADDRESS, 0);
        EEPROM.write(EEPROM_DAWN_MODE_ADDRESS, 0);
        EEPROM.write(EEPROM_CURRENT_MODE_ADDRESS, 0);
        EEPROM.write(EEPROM_ESP_BUTTON_ENABLED_ADDRESS, 1);

        saveFavoritesSettings();
    
        EEPROM.commit();
      }

      // инициализируем настройки лампы значениями из EEPROM
      for (uint8_t i = 0; i < MODE_AMOUNT; i++)
      {
        EEPROM.get(EEPROM_MODES_START_ADDRESS + EEPROM_MODE_STRUCT_SIZE * i, modes[i]);
      }

      for (uint8_t i = 0; i < 7; i++)
      {
        alarms[i].State = EEPROM.read(EEPROM_ALARM_START_ADDRESS + EEPROM_ALARM_STRUCT_SIZE * i);
        alarms[i].Time = ReadInt16(EEPROM_ALARM_START_ADDRESS + EEPROM_ALARM_STRUCT_SIZE * i + 1);
      }

      readFavoritesSettings();

      *espMode = (uint8_t)EEPROM.read(EEPROM_ESP_MODE);
      *onFlag = (bool)EEPROM.read(EEPROM_LAMP_ON_ADDRESS);
      *dawnMode = EEPROM.read(EEPROM_DAWN_MODE_ADDRESS);
      *currentMode = EEPROM.read(EEPROM_CURRENT_MODE_ADDRESS);
      *buttonEnabled = EEPROM.read(EEPROM_ESP_BUTTON_ENABLED_ADDRESS);
    }

    static void SaveModesSettings(int8_t* currentMode, ModeType modes[])
    {
      EEPROM.put(EEPROM_MODES_START_ADDRESS + EEPROM_MODE_STRUCT_SIZE * (*currentMode), modes[*currentMode]);
      EEPROM.commit();
    }
    
    static void HandleEepromTick(bool* settChanged, uint32_t* eepromTimeout, bool* onFlag, int8_t* currentMode, ModeType modes[], void (*saveFavoritesSettings)())
    {
      if (*settChanged && millis() - *eepromTimeout > EEPROM_WRITE_DELAY)
      {
        *settChanged = false;
        *eepromTimeout = millis();
        SaveOnFlag(onFlag);
        SaveModesSettings(currentMode, modes);
        if (EEPROM.read(EEPROM_CURRENT_MODE_ADDRESS) != *currentMode)
        {
          EEPROM.write(EEPROM_CURRENT_MODE_ADDRESS, *currentMode);
        }
        saveFavoritesSettings();
        EEPROM.commit();
      }
    }

    static void SaveAlarmsSettings(uint8_t* alarmNumber, AlarmType alarms[])
    {
      EEPROM.write(EEPROM_ALARM_START_ADDRESS + EEPROM_ALARM_STRUCT_SIZE * (*alarmNumber), alarms[*alarmNumber].State);
      WriteUint16(EEPROM_ALARM_START_ADDRESS + EEPROM_ALARM_STRUCT_SIZE * (*alarmNumber) + 1, alarms[*alarmNumber].Time);
      EEPROM.commit();
    }

    static void SaveEspMode(uint8_t* espMode)
    {
      EEPROM.write(EEPROM_ESP_MODE, *espMode);
      EEPROM.commit();
    }

    static void SaveOnFlag(bool* onFlag)
    {
      EEPROM.write(EEPROM_LAMP_ON_ADDRESS, *onFlag);
      EEPROM.commit();
    }

    static void SaveDawnMode(uint8_t* dawnMode)
    {
      EEPROM.write(EEPROM_DAWN_MODE_ADDRESS, *dawnMode);
      EEPROM.commit();
    }

    static void SaveButtonEnabled(bool* buttonEnabled)
    {
      EEPROM.write(EEPROM_ESP_BUTTON_ENABLED_ADDRESS, *buttonEnabled);
      EEPROM.commit();
    }

    static uint16_t ReadUint16(uint16_t address)
    {
      uint16_t val;
      uint8_t* p = (uint8_t*)&val;
      *p        = EEPROM.read(address);
      *(p + 1)  = EEPROM.read(address + 1);
      return val;
    }

    static void WriteUint16(uint16_t address, uint16_t val)
    {
      uint8_t* p = (uint8_t*)&val;
      EEPROM.write(address, *p);
      EEPROM.write(address + 1, *(p + 1));
      EEPROM.commit();
    }

    static int16_t ReadInt16(uint16_t address)
    {
      int16_t val;
      uint8_t* p = (uint8_t*)&val;
      *p        = EEPROM.read(address);
      *(p + 1)  = EEPROM.read(address + 1);
      return val;
    }

    static void WriteInt16(uint16_t address, int16_t val)
    {
      uint8_t* p = (uint8_t*)&val;
      EEPROM.write(address, *p);
      EEPROM.write(address + 1, *(p + 1));
      EEPROM.commit();      
    }

    static uint32_t ReadUint32(uint16_t address)
    {
      uint32_t val;
      uint8_t* p = (uint8_t*)&val;
      *p        = EEPROM.read(address);
      *(p + 1)  = EEPROM.read(address + 1);
      *(p + 2)  = EEPROM.read(address + 2);
      *(p + 3)  = EEPROM.read(address + 3);
      return val;
    }

    static void WriteUint32(uint16_t address, uint32_t val)
    {
      uint8_t* p = (uint8_t*)&val;
      EEPROM.write(address, *p);
      EEPROM.write(address + 1, *(p + 1));
      EEPROM.write(address + 2, *(p + 2));
      EEPROM.write(address + 3, *(p + 3));
      EEPROM.commit();
    }

    static int32_t ReadInt32(uint16_t address)
    {
      int32_t val;
      uint8_t* p = (uint8_t*)&val;
      *p        = EEPROM.read(address);
      *(p + 1)  = EEPROM.read(address + 1);
      *(p + 2)  = EEPROM.read(address + 2);
      *(p + 3)  = EEPROM.read(address + 3);
      return val;
    }

    static void WriteInt32(uint16_t address, int32_t val)
    {
      uint8_t* p = (uint8_t*)&val;
      EEPROM.write(address, *p);
      EEPROM.write(address + 1, *(p + 1));
      EEPROM.write(address + 2, *(p + 2));
      EEPROM.write(address + 3, *(p + 3));
      EEPROM.commit();      
    }

    static void LoadMqtt(MqttCredentials* cfg)
    {
      memset(cfg, 0, sizeof(MqttCredentials));
      cfg->port = 1883U;
      if (EEPROM.read(EEPROM_MQTT_ADDRESS) != EEPROM_MQTT_MAGIC)
      {
        return;
      }
      cfg->port = ReadUint16(EEPROM_MQTT_PORT_ADDRESS);
      if (cfg->port == 0)
      {
        cfg->port = 1883U;
      }
      ReadChars(EEPROM_MQTT_HOST_ADDRESS, cfg->host, sizeof(cfg->host));
      ReadChars(EEPROM_MQTT_USER_ADDRESS, cfg->user, sizeof(cfg->user));
      ReadChars(EEPROM_MQTT_PASS_ADDRESS, cfg->pass, sizeof(cfg->pass));
      NormalizeMqtt(cfg);
    }

    static void SaveMqtt(MqttCredentials* cfg)
    {
      NormalizeMqtt(cfg);
      EEPROM.write(EEPROM_MQTT_ADDRESS, EEPROM_MQTT_MAGIC);
      WriteUint16Raw(EEPROM_MQTT_PORT_ADDRESS, cfg->port);
      WriteChars(EEPROM_MQTT_HOST_ADDRESS, cfg->host, sizeof(cfg->host));
      WriteChars(EEPROM_MQTT_USER_ADDRESS, cfg->user, sizeof(cfg->user));
      WriteChars(EEPROM_MQTT_PASS_ADDRESS, cfg->pass, sizeof(cfg->pass));
      EEPROM.commit();
    }

    static void NormalizeMqtt(MqttCredentials* cfg)
    {
      TrimAscii(cfg->host);
      TrimAscii(cfg->user);
      TrimAscii(cfg->pass);
      if (cfg->port == 0)
      {
        cfg->port = 1883U;
      }
    }

    static void LoadOtaPassword(char* dst, size_t length)
    {
      if (dst == NULL || length == 0)
      {
        return;
      }
      memset(dst, 0, length);
      if (EEPROM.read(EEPROM_OTA_ADDRESS) != EEPROM_OTA_MAGIC)
      {
        return;
      }
      ReadChars(EEPROM_OTA_PASS_ADDRESS, dst, length);
      TrimAscii(dst);
    }

    static void SaveOtaPassword(const char* src)
    {
      char buf[OTA_PASS_LEN + 1];
      memset(buf, 0, sizeof(buf));
      if (src != NULL)
      {
        strncpy(buf, src, OTA_PASS_LEN);
        TrimAscii(buf);
      }
      EEPROM.write(EEPROM_OTA_ADDRESS, EEPROM_OTA_MAGIC);
      WriteChars(EEPROM_OTA_PASS_ADDRESS, buf, sizeof(buf));
      EEPROM.commit();
    }

  private:
    static void TrimAscii(char* s)
    {
      if (s == NULL)
      {
        return;
      }
      char* start = s;
      while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
      {
        start++;
      }
      if (start != s)
      {
        memmove(s, start, strlen(start) + 1);
      }
      size_t n = strlen(s);
      while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n'))
      {
        s[--n] = '\0';
      }
    }

    static void ReadChars(uint16_t address, char* dst, size_t length)
    {
      if (length == 0)
      {
        return;
      }
      for (size_t i = 0; i < length; i++)
      {
        dst[i] = (char)EEPROM.read(address + i);
      }
      dst[length - 1] = '\0';
    }

    static void WriteChars(uint16_t address, const char* src, size_t length)
    {
      for (size_t i = 0; i < length; i++)
      {
        char c = (src != NULL && i < length - 1) ? src[i] : '\0';
        if (c == '\0' && src != NULL)
        {
          // добиваем хвост нулями, чтобы старый более длинный хост не всплыл
          for (size_t j = i; j < length; j++)
          {
            EEPROM.write(address + j, 0);
          }
          return;
        }
        EEPROM.write(address + i, (uint8_t)c);
        if (c == '\0')
        {
          return;
        }
      }
    }

    static void WriteUint16Raw(uint16_t address, uint16_t val)
    {
      uint8_t* p = (uint8_t*)&val;
      EEPROM.write(address, *p);
      EEPROM.write(address + 1, *(p + 1));
    }
};
