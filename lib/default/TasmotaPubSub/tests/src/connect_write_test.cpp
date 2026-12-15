/*
  connect_write_test.cpp - A CONNECT that does not fully reach the transport fails
  connect() at once (issue #25331).

  TEST_SUITE("connect_write") is version-neutral and runs in all three binaries
  (v311, v5, v5noqos). Before the fix, connect() ignored the CONNECT write result
  and waited the whole socket timeout for a CONNACK that could not come, then
  reported MQTT_CONNECTION_TIMEOUT and stopped the transport a second time.

  Contract checked here:
    - every incomplete CONNECT length, including zero bytes, returns false with
      state MQTT_CONNECT_FAILED, no added virtual time and exactly one stop();
    - the same client reconnects normally afterwards;
    - a complete CONNECT to a silent broker still waits the socket timeout and
      reports MQTT_CONNECTION_TIMEOUT.
*/

#include <cstdint>
#include <vector>

#include "doctest.h"
#include "MockClient.h"
#include "MqttPacket.h"
#include "TestClock.h"

#include "PubSubClient.h"

namespace {

const uint16_t kSocketTimeoutSec = 10;

// Wire length of the CONNECT emitted by connect("relay") on this build.
size_t fullConnectLength() {
    TestClock::instance().reset();
    MockClient client;
    client.pushPacket(MqttPacket::connack(0));
    PubSubClient psc(client);
    psc.setServer("broker.example", 1883);
    REQUIRE(psc.connect("relay"));
    return client.outbound().size();
}

// The client recovers: a later unrestricted attempt with a CONNACK connects.
void checkReconnect(MockClient& client, PubSubClient& psc) {
    client.setWriteLimit(0);
    client.setWriteRefused(false);
    client.clearOutbound();
    client.pushPacket(MqttPacket::connack(0));
    CHECK(psc.connect("relay"));
    CHECK(psc.connected());
    CHECK(psc.state() == MQTT_CONNECTED);
}

}  // namespace

TEST_SUITE("connect_write") {

    TEST_CASE("a partial CONNECT write fails connect at once") {
        const size_t full = fullConnectLength();
        REQUIRE(full > 1);
        for (size_t cut = 1; cut < full; ++cut) {
            CAPTURE(cut);
            TestClock::instance().reset();
            MockClient client;
            PubSubClient psc(client);
            psc.setServer("broker.example", 1883);
            psc.setSocketTimeout(kSocketTimeoutSec);
            client.setWriteLimit(cut);

            const unsigned long start = TestClock::instance().millis();
            CHECK_FALSE(psc.connect("relay"));
            CHECK(TestClock::instance().millis() - start == 0);
            CHECK(psc.state() == MQTT_CONNECT_FAILED);
            CHECK_FALSE(psc.connected());
            CHECK(client.outbound().size() == cut);
            CHECK(client.stopCount() == 1);
#if MQTT_VERSION == MQTT_VERSION_5_0
            CHECK(psc.lastError() == MqttError::WriteFailed);
#endif
            checkReconnect(client, psc);
        }
    }

    TEST_CASE("a zero-byte CONNECT write fails connect at once and closes") {
        TestClock::instance().reset();
        MockClient client;
        PubSubClient psc(client);
        psc.setServer("broker.example", 1883);
        psc.setSocketTimeout(kSocketTimeoutSec);
        client.setWriteRefused(true);

        const unsigned long start = TestClock::instance().millis();
        CHECK_FALSE(psc.connect("relay"));
        CHECK(TestClock::instance().millis() - start == 0);
        CHECK(psc.state() == MQTT_CONNECT_FAILED);
        CHECK_FALSE(psc.connected());
        CHECK_FALSE(client.connected());
        CHECK(client.outbound().empty());
        CHECK(client.stopCount() == 1);
#if MQTT_VERSION == MQTT_VERSION_5_0
        CHECK(psc.lastError() == MqttError::WriteFailed);
#endif
        checkReconnect(client, psc);
    }

    TEST_CASE("a complete CONNECT to a silent broker still waits the socket timeout") {
        TestClock::instance().reset();
        MockClient client;                 // nothing scripted inbound
        PubSubClient psc(client);
        psc.setServer("broker.example", 1883);
        psc.setSocketTimeout(kSocketTimeoutSec);

        const unsigned long start = TestClock::instance().millis();
        CHECK_FALSE(psc.connect("relay"));
        CHECK(TestClock::instance().millis() - start >= kSocketTimeoutSec * 1000UL);
        CHECK(psc.state() == MQTT_CONNECTION_TIMEOUT);
        CHECK_FALSE(psc.connected());
        CHECK(client.stopCount() == 1);
        checkReconnect(client, psc);
    }
}
