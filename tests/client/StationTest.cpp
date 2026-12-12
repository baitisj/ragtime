// A Station's advertised capabilities, UTF-8 snapshot and durable broadcast
// numbering. Socket/JNI/UI interop is tested on-device in android/.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#include "Check.h"
#include "ragtime/client/Station.h"
#include "ragtime/client/View.h"

using namespace ragtime;
namespace
{
constexpr uint64_t now = 1792627200000;
void say(client::Station& client, const std::string& text)
{
    // Deliberately split command lines across the adapter boundary.
    for (char c : text) client.receive(1, {(uint8_t)c}, now);
}
void open(client::Station& client)
{
    client.connected(now);
    auto commands = client.output(1, now);
    CHECK(std::string(commands.begin(), commands.end()).find("MYCALL TESTA") != std::string::npos);
    say(client, "OK\rOK\rWRONG\rWRONG\rOK\rOK\rBCAST PORT 2\rMODE qpsk-r1/3 2300 32 64 1.50 20.00\rOK\r");
    client.output(1, now);
    client.dataPort(true, now);
    CHECK(client.link().groupOpen());
}
}
int main()
{
    const auto directory = std::filesystem::temp_directory_path() /
        ("ragtime-android-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::string text = "CQ π 🚀 \"quote\" \\ slash\nsecond line";
    {
        client::Station client("TESTA", "CN87", directory.string(), now, {"Ragtime test", true});
        open(client);
        CHECK(client.action("broadcast", text, now));
        auto wire = client.output(0, now);
        link::KissDecoder decoder;
        std::vector<link::KissFrame> frames;
        decoder.feed(wire.data(), wire.size(), frames);
        bool hello = false;
        bool heardText = false;
        for (const auto& frame : frames)
        {
            if (frame.command != link::KISS_ACKMODE || frame.payload.size() < 2) continue;
            std::vector<protocol::Record> records;
            auto bytes = std::vector<uint8_t>(frame.payload.begin() + 2, frame.payload.end());
            protocol::decodeFrame(bytes, records);
            for (const auto& record : records)
            {
                if (auto h = record.as<protocol::Hello>())
                {
                    hello = true;
                    CHECK(h->takes & protocol::TAKES_SESSION_FILES);
                    CHECK(h->takes & protocol::TAKES_BROADCAST_FILES);
                    CHECK(h->takes & protocol::TAKES_TEXT);
                }
                if (auto t = record.as<protocol::Text>()) heardText = t->text == text;
            }
        }
        CHECK(hello);
        CHECK(heardText);
        CHECK(client.snapshot(now).find("π 🚀") != std::string::npos);
        CHECK(client.snapshot(now).find("\\\"quote\\\"") != std::string::npos);
        // Raggety on its own has no rig: only a desktop's snapshot does.
        CHECK(client.snapshot(now).find("\"rig\"") == std::string::npos);
        CHECK(client.action("call", "TESTB", now));
        say(client, "OK\rCONNECTED TESTA TESTB 2300\r");
        auto data = client.output(2, now);
        protocol::StreamReader reader;
        std::vector<protocol::Record> records;
        CHECK(reader.feed(data, records));
        CHECK(reader.greeted());
        CHECK_EQ(reader.hello().takes, protocol::TAKES_TEXT | protocol::TAKES_STATUS | protocol::TAKES_SESSION_FILES);
    }
    {
        // The desktop's rig, as a seated phone sees it.
        client::Rig rig;
        CHECK_EQ(client::rigSnapshot(rig),
                 std::string("{\"dial\":0,\"band\":\"\",\"canTune\":false,\"hasTuner\":false,\"tunerRefusal\":\"\",\"receiveOnly\":false,\"receiveOnlyWhy\":\"\","
                             "\"swrTripped\":false,\"swrTrip\":\"\",\"swr\":null,\"autoAlc\":false,\"txLevel\":null}"));
        rig.dialHz = 14105000;
        rig.canTune = true;
        rig.swrTripped = true;
        rig.swrTrip = "SWR 3.4:1";
        rig.swr = 3.44;
        rig.autoAlc = true;
        rig.txLevelDb = -6.25;
        const std::string json = client::rigSnapshot(rig);
        CHECK(json.find("\"dial\":14105000,\"band\":\"20 m\"") != std::string::npos);
        CHECK(json.find("\"swrTripped\":true,\"swrTrip\":\"SWR 3.4:1\",\"swr\":3.4,") != std::string::npos);
        CHECK(json.find("\"autoAlc\":true,\"txLevel\":-6.3}") != std::string::npos || json.find("\"txLevel\":-6.2}") != std::string::npos);
    }
    {
        client::Station client("TESTA", "CN87", directory.string(), now + 1000, {"Ragtime test", true});
        CHECK(client.snapshot(now).find("π 🚀") != std::string::npos);
        open(client);
        CHECK(client.action("broadcast", "after restart", now + 1000));
        uint32_t number = 0;
        std::ifstream(directory / "number") >> number;
        CHECK_EQ(number, 2U);
    }
    std::filesystem::remove_all(directory);
    return ragtime_test::finish();
}
