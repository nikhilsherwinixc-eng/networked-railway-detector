# Networked Railway Obstacle Detector

ESP32 reads distance with an HC-SR04 and publishes it over MQTT.
Survives network loss: readings are buffered and sent after reconnect.

## How it works
(paste the design diagram from Step 5)

| Feature | Implementation |
|---|---|
| Transport | WiFi + MQTT (broker.hivemq.com:1883) |
| Topic | your-unique-topic |
| Payload | {"t":<uptime ms>,"cm":<distance>,"buffered":<bool>} |
| Offline buffer | 50-slot ring buffer, oldest dropped when full |
| Reconnect | Non-blocking, exponential backoff 5 s → 60 s |

## Wiring
![Wiring](docs/wiring-diagram.png)
(include the pin table from Step 3)

## How to run
1. Open <Wokwi link>, press Play.
2. Subscribe to the topic in the HiveMQ web client.
3. Press the button to simulate an outage, then again to restore it.

## Evidence
![Online](docs/1-online-publishing.png)
![Offline](docs/2-offline-buffering.png)
![Flushed](docs/3-buffer-flushed.png)

## Decisions
- Always buffer first, then flush: one code path for online and offline.
- A reading is removed from the buffer only after publish() succeeds.
- Exponential backoff avoids hammering the network or broker.
- Reconnect is non-blocking (no delay), and the socket timeout is 3 s.
- Ring buffer overwrites the oldest data when full: newest readings matter most.
- Flush limited to 5 messages per loop so sensing stays responsive.
- Timestamps are uptime ms (no RTC); NTP would give real time.

## Limitations
- Buffer is in RAM, so a reboot loses unsent readings (could use flash/SPIFFS).
- QoS 0 only (PubSubClient), so delivery is not acknowledged.
- Public broker with no authentication: use TLS + credentials in production.
- Outage is simulated with a button; real outages go through the same path.
