#pragma once
/*
 * Прошивка по Wi-Fi (ArduinoOTA) в обычном режиме STA.
 * Слушает всё время, пока лампа клиент роутера и в EEPROM есть пароль.
 * Пароль вводится в портале WiFiManager (рядом с MQTT) и на странице http://<ip>/,
 * в исходниках его нет. Пустой пароль — порт не открывается.
 * Имя в сети: LedLamp-<chipid>, chipid — 8 шестнадцатеричных символов ESP.getChipId().
 *
 * Отдельный «режим OTA» с кнопки не используется: он сам гас через несколько минут
 * и перезагружал лампу, а включить его из Home Assistant нельзя, если как раз MQTT
 * и сломан. Лампа от сети и почти всегда в STA, пароль закрывает порт 8266.
 * На время заливки эффекты и MQTT останавливаются, на матрице полоска прогресса,
 * сторожевой таймер кормится из цикла и из onProgress.
 */

#ifdef OTA

#include <ArduinoOTA.h>
#include <FastLED.h>
#include "Constants.h"
#include "EepromManager.h"

extern CRGB leds[];
extern bool loadingFlag;

#if USE_MQTT
void mqttSuspendForOta();
void mqttResumeAfterOta();
#endif

class OtaManager
{
  public:
    bool begin(const char* password)
    {
      listening = false;
      updating = false;
      if (espMode != 1U || WiFi.status() != WL_CONNECTED)
      {
        return false;
      }
      if (password == NULL || password[0] == '\0')
      {
        return false;                                       // без пароля порт не открываем
      }

      strncpy(passwordStore, password, OTA_PASS_LEN);
      passwordStore[OTA_PASS_LEN] = '\0';
      snprintf_P(hostname, sizeof(hostname), PSTR("LedLamp-%08X"), ESP.getChipId());

      ArduinoOTA.setHostname(hostname);
      ArduinoOTA.setPort(ESP_OTA_PORT);
      ArduinoOTA.setPassword(passwordStore);
      ArduinoOTA.setRebootOnSuccess(true);

      ArduinoOTA.onStart([this]()
      {
        updating = true;
        progressLit = 0xFFFF;
        ESP.wdtFeed();

        #if USE_MQTT
        mqttSuspendForOta();                                // не публиковать и не переподключаться поверх заливки
        #endif

        #if defined(MOSFET_PIN) && defined(MOSFET_LEVEL)
        digitalWrite(MOSFET_PIN, MOSFET_LEVEL);
        #endif

        FastLED.setBrightness(40);
        fill_solid(leds, NUM_LEDS, CRGB::Black);
        FastLED.show();
        ESP.wdtFeed();

        #ifdef GENERAL_DEBUG
        LOG.println(F("Старт обновления по воздуху"));
        #endif
      });

      ArduinoOTA.onProgress([this](unsigned int progress, unsigned int total)
      {
        showProgress(progress, total);
      });

      ArduinoOTA.onEnd([this]()
      {
        showProgress(1, 1);
        ESP.wdtFeed();
        #ifdef GENERAL_DEBUG
        LOG.println(F("Обновление по воздуху записано, перезапуск"));
        #endif
      });

      ArduinoOTA.onError([this](ota_error_t error)
      {
        (void)error;
        updating = false;
        progressLit = 0xFFFF;
        ESP.wdtFeed();

        #if USE_MQTT
        mqttResumeAfterOta();
        #endif

        FastLED.setBrightness(30);
        fill_solid(leds, NUM_LEDS, CRGB::Red);
        FastLED.show();
        loadingFlag = true;                                  // следующий кадр — снова обычный эффект
        ESP.wdtFeed();

        #ifdef GENERAL_DEBUG
        LOG.printf_P(PSTR("Ошибка OTA: %u\n"), (uint8_t)error);
        #endif
      });

      ArduinoOTA.begin();
      listening = true;

      #ifdef GENERAL_DEBUG
      LOG.print(F("OTA слушает "));
      LOG.print(hostname);
      LOG.print(F(" "));
      LOG.print(WiFi.localIP());
      LOG.printf_P(PSTR(":%u\n"), ESP_OTA_PORT);
      #endif

      return true;
    }

    void HandleOtaUpdate()
    {
      if (!listening)
      {
        return;
      }
      ArduinoOTA.handle();
      ESP.wdtFeed();
    }

    bool IsUpdating() const
    {
      return updating;
    }

    // Раньше два запроса за 30 с открывали окно прошивки и по таймауту перезагружали модуль.
    // Теперь OTA уже слушает: команда и четвёртое нажатие лампу не переключают.
    bool RequestOtaUpdate()
    {
      return false;
    }

  private:
    bool listening = false;
    bool updating = false;
    uint16_t progressLit = 0xFFFF;
    char hostname[24] = {};
    char passwordStore[OTA_PASS_LEN + 1] = {};

    void showProgress(unsigned int progress, unsigned int total)
    {
      ESP.wdtFeed();
      if (total == 0)
      {
        return;
      }
      uint32_t lit = ((uint32_t)progress * NUM_LEDS) / total;
      if (lit > NUM_LEDS)
      {
        lit = NUM_LEDS;
      }
      if ((uint16_t)lit == progressLit)
      {
        return;                                             // не перерисовывать матрицу на каждом пакете
      }
      progressLit = (uint16_t)lit;
      FastLED.setBrightness(40);
      for (uint16_t i = 0; i < NUM_LEDS; i++)
      {
        leds[i] = (i < progressLit) ? CRGB::Blue : CRGB::Black;
      }
      FastLED.show();
      ESP.wdtFeed();
    }
};

#endif
