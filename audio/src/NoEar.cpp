// EarAudio's stand-in where it has nothing to listen through: builds with
// -DRAGTIME_PIPEWIRE=OFF on platforms without a native backend.
#include "ragtime/audio/EarAudio.h"
#include "ragtime/Translate.h"

namespace ragtime
{
namespace audio
{

namespace
{

class NoEar : public EarAudio
{
public:
    void start(Samples, Changed changed) override
    {
        if (changed) changed();
    }
    void stop() override {}
    void choose(const std::string&) override {}
    void setHostPid(std::optional<int>) override {}
    EarStatus status() const override
    {
        EarStatus s;
        s.problem = tr("The Ear listens through PipeWire on Linux and WASAPI on Windows; this build has neither");
        return s;
    }
};

} // namespace

std::unique_ptr<EarAudio> makeEarAudio()
{
    return std::make_unique<NoEar>();
}

} // namespace audio
} // namespace ragtime
