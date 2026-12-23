// A Station's advertised capabilities, UTF-8 snapshot and durable broadcast
// numbering. Socket/JNI/UI interop is tested on-device in android/.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

#include "Check.h"
#include "ragtime/json/Json.h"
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
        // What a plugin that may read the station gets: typed, snake_case,
        // only what was asked, and no rig here.
        {
            json::Value state = client.deskState({"station", "link", "rig", "gear", "stations"}, now);
            const json::Value* st = state.objectAt("station");
            CHECK(st != nullptr && st->stringAt("call") && *st->stringAt("call") == "TESTA");
            CHECK(st != nullptr && st->stringAt("locator") && *st->stringAt("locator") == "CN87");
            const json::Value* l = state.objectAt("link");
            CHECK(l != nullptr && l->boolAt("ready").has_value() && l->boolAt("transmitting").has_value());
            CHECK(state.member("rig") != nullptr && state.member("rig")->isNull());
            const json::Value* g = state.objectAt("gear");
            CHECK(g != nullptr && g->boolAt("auto").has_value() && g->member("path_snr_db") != nullptr);
            CHECK(state.arrayAt("stations") != nullptr);
            CHECK(state.member("ragchew") == nullptr);
        }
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
        // The desktop's hot frequencies, read, and the text to edit.
        CHECK_EQ(client::hotSnapshot("# mine\n7.110 500 # \"home\"\n14.110\n7 066\n"),
                 std::string("{\"entries\":[{\"hz\":7110000,\"band\":\"40 m\",\"width\":\"500 Hz\",\"note\":\"\\\"home\\\"\"},"
                             "{\"hz\":14110000,\"band\":\"20 m\",\"width\":\"\",\"note\":\"\"}],"
                             "\"problems\":[\"line 4: \\\"7 066\\\": \\\"066\\\" is no bandwidth (500 or wide)\"],"
                             "\"text\":\"# mine\\u000a7.110 500 # \\\"home\\\"\\u000a14.110\\u000a7 066\\u000a\"}"));
        CHECK_EQ(client::hotSnapshot(""), std::string("{\"entries\":[],\"problems\":[],\"text\":\"\"}"));

        // A pick from it: the dial in Hz, and its bandwidth if it names one.
        const auto plain = client::qsyAsk("7110000");
        CHECK(plain && plain->hz == 7110000 && !plain->narrow);
        const auto narrow = client::qsyAsk("7110000 500 Hz");
        CHECK(narrow && narrow->hz == 7110000 && narrow->narrow == std::optional<bool>(true));
        const auto wide = client::qsyAsk("5346500 wide");
        CHECK(wide && wide->hz == 5346500 && wide->narrow == std::optional<bool>(false));
        for (const char* bad : {"", " ", "7.110", "-7110000", "7110000 ", "7110000 250", "7110000x", "99999", "500000001", "99999999999999999999"})
            CHECK(!client::qsyAsk(bad));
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
