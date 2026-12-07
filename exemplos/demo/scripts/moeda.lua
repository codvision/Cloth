-- Moeda: gira, flutua e some quando o jogador encosta, com som.

local Moeda = {
    properties = {
        alcance = 1.0,        -- distância (m) do centro do jogador para pegar
        giro = 180,           -- graus por segundo
        som = "sons/moeda.wav",
    },
}

-- Compartilhado por todas as moedas (o módulo é carregado uma vez).
local coletadas = 0

function Moeda:start()
    self.x, self.y, self.z = self.entity:position()
    self.fase = self.x -- cada moeda flutua num tempo diferente
    self.jogador = scene.find("Jogador")
end

function Moeda:update(dt)
    -- Em pé de frente para a câmera (90° em X), girando em torno da vertical (Z).
    local _, _, giroZ = self.entity:rotation()
    self.entity:setRotation(90, 0, giroZ + self.giro * dt)
    local flutua = math.sin(scene.time() * 3 + self.fase) * 0.12
    self.entity:setPosition(self.x, self.y, self.z + flutua)

    if self.jogador and self.jogador:valid() then
        -- Em 3D: o jogador precisa estar também na profundidade (Y) da moeda.
        local px, py, pz = self.jogador:worldPosition()
        local dx, dy, dz = px - self.x, py - self.y, pz - self.z
        if dx * dx + dy * dy + dz * dz < self.alcance * self.alcance then
            coletadas = coletadas + 1
            log.info("Moedas: " .. coletadas)
            scene.playSound(self.som, self.x, self.y, self.z, 0.8)
            self.entity:destroy()
        end
    end
end

return Moeda
