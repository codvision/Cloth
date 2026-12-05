-- Moeda: gira, flutua e some quando o jogador encosta, com som.

local Moeda = {
    properties = {
        alcance = 0.9,        -- distância (m) do centro do jogador para pegar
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
    local _, giroY = self.entity:rotation()
    self.entity:setRotation(90, giroY + self.giro * dt, 0)
    local flutua = math.sin(scene.time() * 3 + self.fase) * 0.12
    self.entity:setPosition(self.x, self.y + flutua, self.z)

    if self.jogador and self.jogador:valid() then
        local px, py = self.jogador:worldPosition()
        local dx, dy = px - self.x, py - self.y
        if dx * dx + dy * dy < self.alcance * self.alcance then
            coletadas = coletadas + 1
            log.info("Moedas: " .. coletadas)
            scene.playSound(self.som, self.x, self.y, self.z, 0.8)
            self.entity:destroy()
        end
    end
end

return Moeda
