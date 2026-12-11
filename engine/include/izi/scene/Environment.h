#pragma once

#include "izi/audio/AudioEnvironment.h"
#include "izi/render/ColorGrading.h"
#include "izi/render/DepthOfField.h"
#include "izi/render/TemporalAA.h"

#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <string>

namespace izi {

// Iluminação e atmosfera de uma cena. Cores em espaço linear.
struct Environment {
    float sunAzimuthDegrees = 40.0f;   // 0 = luz vindo da câmera (+Z), 90 = vindo da direita (+X)
    float sunElevationDegrees = 38.0f; // altura do sol acima do horizonte
    glm::vec3 sunColor{1.0f, 0.9f, 0.76f};
    float sunIntensity = 2.6f;

    glm::vec3 skyColor{0.62f, 0.76f, 1.0f}; // luz ambiente vinda de cima
    float skyIntensity = 0.3f;
    glm::vec3 groundColor{1.0f, 0.9f, 0.8f}; // luz refletida pelo chão
    float groundIntensity = 0.05f;

    // Céu de imagem: um panorama equirretangular do projeto (.hdr de preferência; .png e
    // .jpg também servem). Vazio = céu procedural (cores abaixo). Com imagem, ela aparece
    // no fundo e ilumina a cena (luz difusa e reflexos); as cores de céu e chão da luz
    // ambiente deixam de valer.
    std::string skyImage;
    float skyImageRotation = 0.0f;  // graus, em torno do eixo vertical
    float skyImageIntensity = 1.0f; // brilho do panorama (fundo e luz)
    float reflectionIntensity = 1.0f; // força dos reflexos do céu nos materiais

    glm::vec3 skyZenithColor{0.22f, 0.38f, 0.70f}; // cor do céu visível, no alto
    glm::vec3 fogColor{0.34f, 0.40f, 0.50f};       // névoa e horizonte do céu
    float fogDensity = 0.02f;   // névoa por distância: separa visualmente as camadas
    float fogStart = 14.0f;     // distância da câmera onde a névoa começa
    float fogSunScatter = 0.6f; // brilho da névoa na direção do sol

    // Névoa volumétrica: a luz do sol e das lâmpadas aparece no ar, e as sombras cortam
    // essa luz em feixes. Mais densa embaixo (altura da base) e rareando para cima.
    bool volumetricFog = false;
    float volumetricDensity = 0.03f;      // por metro, na altura da base
    float volumetricHeightFalloff = 0.2f; // quanto rareia a cada metro acima da base
    float volumetricBaseHeight = 0.0f;    // metros (Z)
    float volumetricAnisotropy = 0.5f;    // 0 = espalha igual para todo lado; > 0 = brilha contra a luz
    float volumetricIntensity = 1.0f;     // multiplica a luz espalhada
    float volumetricDistance = 40.0f;     // até onde, a partir da câmera, a névoa é calculada

    bool shadows = true;
    float shadowDistance = 40.0f; // até onde, a partir da câmera, há sombras
    float shadowSoftness = 1.0f;  // raio do filtro de sombra, em texels
    bool localShadows = true;     // sombras das luzes pontuais e spots (as que pedem sombra)

    float exposure = 0.8f;
    float bloomIntensity = 0.04f;
    float vignette = 0.25f;
    Antialiasing antialiasing = Antialiasing::Taa;
    ColorGrading grading;     // correção de cor da imagem final
    DepthOfField depthOfField; // desfoque pela distância do foco, por camada
    AudioEnvironment audio;    // eco fora das zonas e efeitos de som por camada

    // Direção em que a luz do sol viaja (normalizada).
    glm::vec3 sunDirection() const {
        const float az = glm::radians(sunAzimuthDegrees);
        const float el = glm::radians(sunElevationDegrees);
        // Z para cima; azimute 0 = sol atrás da câmera lateral (-Y), 90 = à direita (+X).
        const glm::vec3 towardSun{std::cos(el) * std::sin(az), -std::cos(el) * std::cos(az),
                                  std::sin(el)};
        return -towardSun;
    }
};

} // namespace izi
