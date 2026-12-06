#pragma once

#include <WiFiManager.h>
#include "EepromManager.h"


class CaptivePortalManager
{
  public:
    static bool captivePortalCalled;
    static WiFiManagerParameter* hostParam;
    static WiFiManagerParameter* portParam;
    static WiFiManagerParameter* userParam;
    static WiFiManagerParameter* passParam;

    CaptivePortalManager(WiFiManager *wifiManager);
    ~CaptivePortalManager();
    static void refreshFromEeprom();
    static void saveFromPortal();

  private:
    WiFiManager *wifiManager = NULL;
    static void setParam(WiFiManagerParameter* param, const char* value);
    static void captivePortalManagerCallback(WiFiManager *wifiManager);
    static void saveConfigCallback();
};


CaptivePortalManager::CaptivePortalManager(WiFiManager *wifiManager)
{
  this->wifiManager = wifiManager;
  if (wifiManager == NULL)
  {
    return;
  }

  MqttCredentials cfg;
  EepromManager::LoadMqtt(&cfg);
  char portBuf[8];
  snprintf_P(portBuf, sizeof(portBuf), PSTR("%u"), cfg.port);

  if (hostParam == NULL)
  {
    wifiManager->addParameter(new WiFiManagerParameter(
      "<br/><b>MQTT</b> (пустой хост — выкл.; DNS-имя или IP; без TLS)<br/>"));
    hostParam = new WiFiManagerParameter("mqtt_host", "MQTT брокер (имя или IP)", cfg.host, MQTT_HOST_LEN);
    portParam = new WiFiManagerParameter("mqtt_port", "Порт MQTT", portBuf, 5);
    userParam = new WiFiManagerParameter("mqtt_user", "Пользователь MQTT", cfg.user, MQTT_USER_LEN);
    passParam = new WiFiManagerParameter("mqtt_pass", "Пароль MQTT", cfg.pass, MQTT_PASS_LEN, "type='password'");
    wifiManager->addParameter(hostParam);
    wifiManager->addParameter(portParam);
    wifiManager->addParameter(userParam);
    wifiManager->addParameter(passParam);
  }
  else
  {
    refreshFromEeprom();
  }

  wifiManager->setAPCallback(CaptivePortalManager::captivePortalManagerCallback);
  wifiManager->setSaveConfigCallback(CaptivePortalManager::saveConfigCallback);
}

CaptivePortalManager::~CaptivePortalManager()
{
  this->wifiManager = NULL;
}

void CaptivePortalManager::captivePortalManagerCallback(WiFiManager *wifiManager)
{
  (void)wifiManager;
  CaptivePortalManager::captivePortalCalled = true;
}

void CaptivePortalManager::saveConfigCallback()
{
  saveFromPortal();
}

void CaptivePortalManager::setParam(WiFiManagerParameter* param, const char* value)
{
  if (param == NULL || param->getValue() == NULL)
  {
    return;
  }
  char* dst = const_cast<char*>(param->getValue());
  memset(dst, 0, param->getValueLength() + 1);
  if (value != NULL)
  {
    strncpy(dst, value, param->getValueLength());
  }
}

void CaptivePortalManager::refreshFromEeprom()
{
  MqttCredentials cfg;
  EepromManager::LoadMqtt(&cfg);
  char portBuf[8];
  snprintf_P(portBuf, sizeof(portBuf), PSTR("%u"), cfg.port);
  setParam(hostParam, cfg.host);
  setParam(portParam, portBuf);
  setParam(userParam, cfg.user);
  setParam(passParam, cfg.pass);
}

void CaptivePortalManager::saveFromPortal()
{
  if (hostParam == NULL || portParam == NULL || userParam == NULL || passParam == NULL)
  {
    return;
  }
  MqttCredentials cfg;
  memset(&cfg, 0, sizeof(cfg));
  strncpy(cfg.host, hostParam->getValue(), MQTT_HOST_LEN);
  strncpy(cfg.user, userParam->getValue(), MQTT_USER_LEN);
  strncpy(cfg.pass, passParam->getValue(), MQTT_PASS_LEN);
  long port = atol(portParam->getValue());
  if (port < 1 || port > 65535L)
  {
    port = 1883L;
  }
  cfg.port = (uint16_t)port;
  EepromManager::SaveMqtt(&cfg);
}
