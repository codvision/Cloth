#include "izi/audio/AudioClip.h"
#include "izi/audio/AudioStream.h"
#include "izi/audio/Reverb.h"
#include "izi/audio/Mixer.h"
#include "izi/audio/SceneAudio.h"
#include "izi/scene/Scene.h"
#include "izi/scene/SceneSerializer.h"

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <fstream>
#include <filesystem>
#include <memory>
#include <vector>

using namespace izi;

namespace {

std::shared_ptr<const AudioClip> constantClip(float value, std::size_t frames, int rate = 48000, int channels = 1) {
    auto clip = std::make_shared<AudioClip>();
    clip->sampleRate = rate;
    clip->channels = channels;
    clip->samples.assign(frames * static_cast<std::size_t>(channels), value);
    return clip;
}

std::vector<float> mixFrames(Mixer& mixer, std::size_t frames) {
    std::vector<float> out(frames * 2);
    mixer.mix(out.data(), frames);
    return out;
}

const std::filesystem::path kSamples(IZI_SAMPLES_DIR);
const std::filesystem::path kTestData(IZI_TEST_DATA_DIR);

} // namespace

TEST_CASE("WAV: gravar e ler de volta preserva o som") {
    AudioClip clip;
    clip.sampleRate = 22050;
    clip.channels = 2;
    for (int i = 0; i < 100; ++i) {
        clip.samples.push_back(std::sin(static_cast<float>(i) * 0.1f) * 0.5f);
        clip.samples.push_back(-0.25f);
    }
    const auto bytes = encodeWav(clip);
    std::string error;
    const auto decoded = decodeWav(bytes, &error);
    REQUIRE_MESSAGE(decoded, error);
    CHECK(decoded->sampleRate == 22050);
    CHECK(decoded->channels == 2);
    REQUIRE(decoded->frames() == 100);
    for (std::size_t i = 0; i < clip.samples.size(); ++i) {
        CHECK(decoded->samples[i] == doctest::Approx(clip.samples[i]).epsilon(0.001));
    }
    CHECK(decoded->duration() == doctest::Approx(100.0f / 22050.0f));
}

TEST_CASE("WAV: arquivos inválidos são recusados com mensagem") {
    std::string error;
    const std::vector<std::uint8_t> garbage{'R', 'I', 'F', 'F', 0, 0};
    CHECK_FALSE(decodeWav(garbage, &error));
    CHECK_FALSE(error.empty());

    // Cabeçalho certo, formato que não é PCM (ADPCM = 2).
    AudioClip clip;
    clip.samples = {0.0f, 0.1f};
    auto bytes = encodeWav(clip);
    bytes[20] = 2;
    CHECK_FALSE(decodeWav(bytes, &error));
    CHECK(isAudioFile("a/b/SOM.WAV"));
    CHECK(isAudioFile("musica.ogg"));
    CHECK_FALSE(isAudioFile("modelo.glb"));
}

TEST_CASE("sons do exemplo e Ogg Vorbis carregam") {
    std::string error;
    const auto wind = loadAudio(kSamples / "demo/sons/vento.wav", &error);
    REQUIRE_MESSAGE(wind, error);
    CHECK(wind->channels == 1);
    CHECK(wind->duration() == doctest::Approx(8.0f).epsilon(0.01));

    const auto tone = loadAudio(kTestData / "tom440.ogg", &error);
    REQUIRE_MESSAGE(tone, error);
    CHECK(tone->channels == 2);
    CHECK(tone->sampleRate == 22050);
    CHECK(tone->duration() == doctest::Approx(0.5f).epsilon(0.05));
    float peak = 0.0f;
    for (const float s : tone->samples) {
        peak = std::max(peak, std::abs(s));
    }
    CHECK(peak > 0.08f); // tem som de verdade (o seno de teste tem amplitude 1/8), não silêncio
    CHECK_FALSE(loadAudio(kTestData / "nao_existe.ogg", &error));
}

TEST_CASE("mixer: volume, pan e grupos") {
    Mixer mixer(48000);
    const auto clip = constantClip(0.5f, 48000);
    const VoiceId voice = mixer.play(clip);
    REQUIRE(voice != 0);
    auto out = mixFrames(mixer, 64);
    CHECK(out[0] == doctest::Approx(0.5f));
    CHECK(out[1] == doctest::Approx(0.5f));

    mixer.setGainPan(voice, 1.0f, -1.0f); // toda à esquerda
    mixFrames(mixer, 256);                // rampa
    out = mixFrames(mixer, 64);
    CHECK(out[0] == doctest::Approx(0.5f));
    CHECK(out[1] == doctest::Approx(0.0f));

    mixer.setGainPan(voice, 1.0f, 0.0f);
    mixer.setBusVolume(AudioBus::Effects, 0.5f);
    mixFrames(mixer, 256);
    out = mixFrames(mixer, 64);
    CHECK(out[0] == doctest::Approx(0.25f));
    mixer.setBusVolume(AudioBus::Music, 0.0f); // outro grupo: não muda nada aqui
    out = mixFrames(mixer, 64);
    CHECK(out[0] == doctest::Approx(0.25f));

    mixer.setPaused(true);
    out = mixFrames(mixer, 64);
    CHECK(out[0] == 0.0f);
    CHECK(mixer.isPlaying(voice));
}

TEST_CASE("mixer: fim do som, laço, reamostragem e parada suave") {
    Mixer mixer(48000);
    // 24 kHz numa saída de 48 kHz: 100 quadros do clipe viram 200 de saída.
    const VoiceId once = mixer.play(constantClip(0.3f, 100, 24000));
    mixFrames(mixer, 150);
    CHECK(mixer.isPlaying(once));
    mixFrames(mixer, 100);
    CHECK_FALSE(mixer.isPlaying(once));
    CHECK(mixer.voiceCount() == 0);

    VoiceParams loop;
    loop.loop = true;
    const VoiceId looping = mixer.play(constantClip(0.3f, 100), loop);
    mixFrames(mixer, 1000);
    CHECK(mixer.isPlaying(looping));
    mixer.stop(looping, 0.01f); // 480 quadros
    CHECK_FALSE(mixer.isPlaying(looping));
    CHECK(mixer.voiceCount() == 1); // ainda saindo
    const auto out = mixFrames(mixer, 240);
    CHECK(out[2 * 239] < out[0]); // volume caindo
    mixFrames(mixer, 400);
    CHECK(mixer.voiceCount() == 0);

    CHECK(mixer.play(std::shared_ptr<const AudioClip>{}) == 0);
    CHECK(mixer.play(std::shared_ptr<AudioStream>{}) == 0);
    CHECK(mixer.play(constantClip(0.1f, 0)) == 0);
}

TEST_CASE("mixer: soma alta é limitada sem passar de 1") {
    Mixer mixer(48000);
    for (int i = 0; i < 8; ++i) {
        mixer.play(constantClip(0.9f, 1000));
    }
    const auto out = mixFrames(mixer, 32);
    CHECK(out[0] <= 1.0f);
    CHECK(out[0] > 0.8f);
}

TEST_CASE("som posicional: atenuação e lado") {
    CHECK(SceneAudio::attenuation(1.0f, 2.0f, 10.0f) == doctest::Approx(1.0f));
    CHECK(SceneAudio::attenuation(10.0f, 2.0f, 10.0f) == doctest::Approx(0.0f));
    const float middle = SceneAudio::attenuation(6.0f, 2.0f, 10.0f);
    CHECK(middle > 0.0f);
    CHECK(middle < 0.5f);

    const SceneAudio::Listener origin; // direita = +X
    const auto right = SceneAudio::spatialize({5.0f, 0.0f, 0.0f}, origin, 1.0f, 20.0f);
    const auto left = SceneAudio::spatialize({-5.0f, 0.0f, 0.0f}, origin, 1.0f, 20.0f);
    CHECK(right.pan > 0.2f);
    CHECK(left.pan == doctest::Approx(-right.pan));
    CHECK(right.gain == doctest::Approx(left.gain));
    // Profundidade (Y) pesa menos que o lado: o fundo não some só por estar atrás.
    const auto deep = SceneAudio::spatialize({0.0f, 10.0f, 0.0f}, origin, 1.0f, 20.0f);
    const auto side = SceneAudio::spatialize({10.0f, 0.0f, 0.0f}, origin, 1.0f, 20.0f);
    CHECK(deep.gain > side.gain);
    CHECK(deep.pan == doctest::Approx(0.0f));

    // Câmera olhando para +Y (vista lateral): ouve à frente, com a direita da tela = +X.
    CameraData camera;
    camera.position = {3.0f, -8.0f, 2.0f};
    camera.view = glm::lookAt(camera.position, glm::vec3(3.0f, 0.0f, 1.0f), glm::vec3(0, 0, 1));
    const SceneAudio::Listener listener = SceneAudio::listenerFor(camera, 8.0f);
    CHECK(listener.position.x == doctest::Approx(3.0f));
    CHECK(listener.position.y > -1.0f);
    CHECK(listener.right.x == doctest::Approx(1.0f));
    // Câmera virada (olhando para -X): a direita da tela passa a ser +Y.
    camera.view = glm::lookAt(glm::vec3(0.0f), glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0, 0, 1));
    CHECK(SceneAudio::listenerFor(camera, 8.0f).right.y == doctest::Approx(1.0f));
}

TEST_CASE("SceneAudio toca as fontes no jogo e para tudo ao sair") {
    Mixer mixer(48000);
    int loads = 0;
    SceneAudio audio(mixer, [&](const std::string& path) -> std::shared_ptr<const AudioClip> {
        ++loads;
        return path == "sons/vento.wav" ? constantClip(0.2f, 4800) : nullptr;
    });

    Scene scene;
    Entity wind = scene.createEntity("Vento");
    AudioSourceComponent source;
    source.clip = "sons/vento.wav";
    source.spatial = false;
    wind.add<AudioSourceComponent>(source);
    Entity missing = scene.createEntity("Sem arquivo");
    AudioSourceComponent broken;
    broken.clip = "sons/nao_existe.wav";
    missing.add<AudioSourceComponent>(broken);

    audio.update(scene, 0.016f); // editando: nada toca
    CHECK(mixer.voiceCount() == 0);

    scene.beginPlay();
    audio.update(scene, 0.016f);
    CHECK(mixer.voiceCount() == 1);
    const VoiceId voice = wind.get<AudioSourceStateComponent>().voice;
    CHECK(mixer.isPlaying(voice));
    audio.update(scene, 0.016f); // não recomeça a cada quadro
    CHECK(mixer.voiceCount() == 1);
    CHECK(loads == 2);

    scene.endPlay();
    audio.update(scene, 0.016f);
    CHECK_FALSE(mixer.isPlaying(voice));
}

TEST_CASE("sons do personagem seguem pulo, pouso e passos") {
    Mixer mixer(48000);
    std::vector<std::string> played;
    SceneAudio audio(mixer, [&](const std::string& path) {
        played.push_back(path);
        return constantClip(0.2f, 480);
    });

    Scene scene;
    Entity player = scene.createEntity("Jogador");
    player.add<CapsuleColliderComponent>();
    player.add<CharacterControllerComponent>();
    CharacterAudioComponent sounds;
    sounds.jumpClip = "pulo";
    sounds.landClip = "pouso";
    sounds.stepClip = "passo";
    sounds.stepDistance = 1.0f;
    player.add<CharacterAudioComponent>(sounds);

    scene.beginPlay();
    audio.update(scene, 0.016f); // primeiro quadro só registra o estado
    CHECK(played.empty());

    auto& state = player.get<CharacterStateComponent>();
    ++state.jumps;
    audio.update(scene, 0.016f);
    REQUIRE(played.size() == 1);
    CHECK(played.back() == "pulo");

    ++state.landings;
    state.landingSpeed = 12.0f;
    audio.update(scene, 0.016f);
    CHECK(played.back() == "pouso");

    // Andar no chão: um passo a cada metro.
    state.grounded = true;
    state.velocity.x = 5.0f;
    const std::size_t before = played.size();
    // Durante o jogo, a posição desenhada (e ouvida) é a interpolada.
    auto& interpolation = player.get<InterpolationComponent>();
    for (int i = 0; i < 25; ++i) {
        interpolation.render.x += 0.1f;
        audio.update(scene, 0.016f);
    }
    const auto steps = static_cast<int>(played.size() - before);
    CHECK(steps >= 2);
    CHECK(steps <= 3);
    CHECK(played.back() == "passo");
}

namespace {

// Senoide mono (para medir o filtro).
std::shared_ptr<const AudioClip> sineClip(float hz, std::size_t frames, int rate = 48000) {
    auto clip = std::make_shared<AudioClip>();
    clip->sampleRate = rate;
    clip->samples.resize(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        clip->samples[i] = 0.5f * std::sin(6.2831853f * hz * static_cast<float>(i) / static_cast<float>(rate));
    }
    return clip;
}

float peak(const std::vector<float>& samples, std::size_t from = 0) {
    float p = 0.0f;
    for (std::size_t i = from; i < samples.size(); ++i) {
        p = std::max(p, std::abs(samples[i]));
    }
    return p;
}

std::filesystem::path writeTempWav(const AudioClip& clip, const char* name) {
    const auto path = std::filesystem::temp_directory_path() / name;
    const auto bytes = encodeWav(clip);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                static_cast<std::streamsize>(bytes.size()));
    return path;
}

} // namespace

TEST_CASE("mixer: passa-baixa abafa agudos e deixa graves") {
    Mixer mixer(48000);
    VoiceParams params;
    params.lowpass = 500.0f;
    mixer.play(sineClip(8000.0f, 48000), params);
    const float high = peak(mixFrames(mixer, 4800), 2000);
    mixer.stopAll(0.002f);
    mixFrames(mixer, 480);
    mixer.play(sineClip(100.0f, 48000), params);
    const float low = peak(mixFrames(mixer, 4800), 2000);
    CHECK(high < 0.05f);
    CHECK(low > 0.4f);
}

TEST_CASE("mixer: reverberação deixa cauda depois do som") {
    Mixer mixer(48000);
    mixer.setReverb({0.8f, 0.3f, 0.5f, 1.0f});
    VoiceParams params;
    params.reverbSend = 1.0f;
    mixer.play(constantClip(0.5f, 2400), params); // 50 ms
    mixFrames(mixer, 2400);
    const auto tail = mixFrames(mixer, 4800);
    CHECK(mixer.voiceCount() == 0);
    CHECK(peak(tail) > 0.001f); // o lugar ainda soa

    // Sem envio, nada de cauda.
    Mixer dry(48000);
    dry.setReverb({0.8f, 0.3f, 0.5f, 1.0f});
    dry.play(constantClip(0.5f, 2400));
    mixFrames(dry, 2400);
    CHECK(peak(mixFrames(dry, 4800)) == 0.0f);
}

TEST_CASE("reverberação: mistura entre lugares") {
    const ReverbSettings a{0.2f, 0.8f, 0.0f, 1.0f};
    const ReverbSettings b{1.0f, 0.0f, 0.6f, 0.5f};
    const ReverbSettings m = mixReverb(a, b, 0.5f);
    CHECK(m.roomSize == doctest::Approx(0.6f));
    CHECK(m.wet == doctest::Approx(0.3f));
    CHECK(mixReverb(a, b, 2.0f) == b);
}

TEST_CASE("stream: toca do arquivo igual ao som inteiro, com laço e fim") {
    AudioClip clip;
    clip.sampleRate = 48000;
    clip.channels = 2;
    const std::size_t frames = AudioStream::kRingFrames * 2 + 1000; // maior que o anel
    clip.samples.resize(frames * 2);
    for (std::size_t i = 0; i < frames; ++i) {
        clip.samples[i * 2] = static_cast<float>(i % 1000) / 1000.0f - 0.5f;
        clip.samples[i * 2 + 1] = -clip.samples[i * 2];
    }
    const auto path = writeTempWav(clip, "izi_test_stream.wav");
    CHECK(audioDuration(path).value_or(0.0f) == doctest::Approx(static_cast<float>(frames) / 48000.0f));

    std::string error;
    auto stream = AudioStream::open(path, false, &error);
    REQUIRE(stream);
    CHECK(stream->channels() == 2);
    CHECK(stream->available() == AudioStream::kRingFrames); // começa cheio

    Mixer mixer(48000);
    const VoiceId voice = mixer.play(stream);
    REQUIRE(voice != 0);
    std::size_t played = 0;
    bool same = true;
    while (played < frames) {
        mixer.pumpStreams();
        const auto out = mixFrames(mixer, 512);
        for (std::size_t f = 0; f < 512 && played + f < frames; ++f) {
            const float expected = std::round(clip.samples[(played + f) * 2] * 32767.0f) / 32767.0f;
            if (same && std::abs(out[f * 2] - expected) >= 2e-4f) {
                MESSAGE("diferença no quadro ", played + f, ": ", out[f * 2], " esperado ", expected);
                same = false;
            }
        }
        played += 512;
    }
    CHECK(same);
    mixFrames(mixer, 512);
    CHECK(mixer.voiceCount() == 0); // acabou sozinho

    // Em laço, continua depois do fim do arquivo.
    auto looping = AudioStream::open(path, true);
    REQUIRE(looping);
    const VoiceId again = mixer.play(looping);
    for (std::size_t i = 0; i < frames / 512 + 20; ++i) {
        mixer.pumpStreams();
        mixFrames(mixer, 512);
    }
    CHECK(mixer.isPlaying(again));
    mixer.stopAll(0.002f);
    mixFrames(mixer, 512);
    CHECK(mixer.voiceCount() == 0);
    // O arquivo fica aberto enquanto há quem segure o stream (no Windows, não dá para apagar).
    stream.reset();
    looping.reset();
    std::error_code ec;
    std::filesystem::remove(path, ec);
    CHECK_FALSE(ec);

    CHECK_FALSE(AudioStream::open(kTestData / "nao_existe.ogg", false, &error));
}

TEST_CASE("stream: Ogg do exemplo") {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(kSamples)) {
        if (entry.path().extension() != ".ogg") {
            continue;
        }
        auto stream = AudioStream::open(entry.path(), false);
        REQUIRE(stream);
        const auto clip = loadAudio(entry.path());
        REQUIRE(clip);
        CHECK(stream->sampleRate() == clip->sampleRate);
        CHECK(audioDuration(entry.path()).value_or(0.0f) == doctest::Approx(clip->duration()).epsilon(0.01));
        std::vector<float> first(64 * static_cast<std::size_t>(stream->channels()));
        CHECK(stream->read(first.data(), 64) == 64);
        CHECK(first[10] == doctest::Approx(clip->samples[10]).epsilon(0.01));
        break;
    }
}

TEST_CASE("zonas de reverberação: peso na borda, a menor ganha, mistura com o de fora") {
    CHECK(SceneAudio::zoneWeight({0, 0, 0}, {0, 0, 0}, {10, 10, 10}, 2.0f) == doctest::Approx(1.0f));
    CHECK(SceneAudio::zoneWeight({4, 0, 0}, {0, 0, 0}, {10, 10, 10}, 2.0f) == doctest::Approx(0.5f));
    CHECK(SceneAudio::zoneWeight({6, 0, 0}, {0, 0, 0}, {10, 10, 10}, 2.0f) == 0.0f);
    CHECK(SceneAudio::zoneWeight({4.9f, 0, 0}, {0, 0, 0}, {10, 10, 10}, 0.0f) == 1.0f);

    Scene scene;
    scene.environment().audio.outdoor = {0.3f, 0.5f, 0.0f, 1.0f};
    Entity big = scene.createEntity("Caverna");
    ReverbZoneComponent cave;
    cave.size = {40, 40, 40};
    cave.reverb = {0.9f, 0.2f, 0.4f, 1.0f};
    cave.fade = 1.0f;
    big.add<ReverbZoneComponent>(cave);
    Entity small = scene.createEntity("Sala");
    small.get<TransformComponent>().position = {10, 0, 0};
    ReverbZoneComponent room;
    room.size = {4, 4, 4};
    room.reverb = {0.4f, 0.6f, 0.2f, 0.8f};
    room.fade = 1.0f;
    small.add<ReverbZoneComponent>(room);

    CHECK(SceneAudio::reverbAt(scene, {0, 0, 0}) == cave.reverb);
    CHECK(SceneAudio::reverbAt(scene, {10, 0, 0}) == room.reverb); // as duas cheias: a menor
    CHECK(SceneAudio::reverbAt(scene, {100, 0, 0}) == scene.environment().audio.outdoor);
    const ReverbSettings edge = SceneAudio::reverbAt(scene, {19.5f, 0, 0}); // meio da transição
    CHECK(edge.wet == doctest::Approx(0.2f));

    // Camadas: a da entidade ou a do ancestral.
    Entity parent = scene.createEntity("Fundo");
    parent.add<LayerComponent>(LayerComponent{DepthLayer::Far});
    Entity child = scene.createEntity("Pássaro");
    scene.setParent(child, parent);
    scene.environment().audio.layer(DepthLayer::Far).lowpass = 1234.0f;
    CHECK(SceneAudio::layerEffect(scene, child.handle()).lowpass == 1234.0f);
    CHECK(SceneAudio::layerEffect(scene, small.handle()) == scene.environment().audio.layer(DepthLayer::Gameplay));

    // Arquivo de cena guarda zona, som de camada e "tocar do disco".
    Entity music = scene.createEntity("Música");
    AudioSourceComponent source;
    source.clip = "sons/tema.ogg";
    source.stream = true;
    music.add<AudioSourceComponent>(source);
    Scene loaded;
    REQUIRE(SceneSerializer::fromString(loaded, SceneSerializer::toString(scene)));
    CHECK(loaded.environment().audio == scene.environment().audio);
    CHECK(loaded.findByName("Sala").get<ReverbZoneComponent>().reverb == room.reverb);
    CHECK(loaded.findByName("Música").get<AudioSourceComponent>().stream);
}

TEST_CASE("SceneAudio toca do disco as fontes com stream") {
    AudioClip clip;
    clip.sampleRate = 48000;
    clip.samples.assign(48000, 0.25f);
    const auto path = writeTempWav(clip, "izi_test_scene_stream.wav");
    Mixer mixer(48000);
    int loads = 0;
    int opens = 0;
    SceneAudio audio(
        mixer,
        [&](const std::string&) -> std::shared_ptr<const AudioClip> {
            ++loads;
            return nullptr;
        },
        [&](const std::string&, bool loop) {
            ++opens;
            return AudioStream::open(path, loop);
        });
    Scene scene;
    Entity e = scene.createEntity("Música");
    AudioSourceComponent source;
    source.clip = "sons/longa.wav";
    source.spatial = false;
    source.bus = AudioBus::Music;
    source.stream = true;
    source.loop = false; // laços entram com fade
    e.add<AudioSourceComponent>(source);
    scene.beginPlay();
    audio.update(scene, 0.016f);
    CHECK(opens == 1);
    CHECK(loads == 0);
    CHECK(mixer.voiceCount() == 1);
    const auto out = mixFrames(mixer, 4800);
    CHECK(out[4000] == doctest::Approx(0.25f).epsilon(0.01));
    scene.endPlay();
    audio.update(scene, 0.016f);
    mixFrames(mixer, 48000);
    CHECK(mixer.voiceCount() == 0);
    std::error_code ec; // a thread do mixer pode segurar o stream por um instante
    std::filesystem::remove(path, ec);
}

TEST_CASE("NaN nos parâmetros não estraga a saída nem o eco") {
    Mixer mixer(48000);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    mixer.setReverb({nan, nan, nan, nan});
    VoiceParams params;
    params.gain = nan;
    params.pan = nan;
    params.pitch = nan;
    params.reverbSend = nan;
    params.lowpass = nan;
    const VoiceId voice = mixer.play(constantClip(0.5f, 4800), params);
    REQUIRE(voice != 0);
    mixer.setGainPan(voice, nan, nan);
    mixer.setEffects(voice, nan, nan);
    mixer.setReverb({0.8f, 0.3f, 0.5f, 1.0f});
    mixer.setGainPan(voice, 1.0f, 0.0f);
    mixer.setEffects(voice, 0.0f, 1.0f);
    const auto out = mixFrames(mixer, 9600);
    bool finite = true;
    for (const float v : out) {
        finite = finite && std::isfinite(v);
    }
    CHECK(finite);
    CHECK(peak(out) > 0.0f);
}
