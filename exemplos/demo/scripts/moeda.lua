-- Moeda: gira, flutua e some quando o jogador encosta, com som.
-- A entidade tem um Gatilho ("Dispara com: Jogador", "Só uma vez"): a engine chama
-- onEnter quando o jogador entra na caixa dele, sem precisar medir distâncias.

local Moeda = {
    properties = {
        giro = 180,           -- graus por segundo
        som = "sons/moeda.wav",
    },
}

-- Compartilhado por todas as moedas (o módulo é carregado uma vez).
local coletadas = 0

function Moeda:start()
    self.x, self.y, self.z = self.entity:position()
    self.fase = self.x -- cada moeda flutua num tempo diferente
end

function Moeda:update(dt)
    if self.pega then
        return
    end
    -- Em pé de frente para a câmera (90° em X), girando em torno da vertical (Z).
    local _, _, giroZ = self.entity:rotation()
    self.entity:setRotation(90, 0, giroZ + self.giro * dt)
    local flutua = math.sin(scene.time() * 3 + self.fase) * 0.12
    self.entity:setPosition(self.x, self.y, self.z + flutua)
end

function Moeda:onEnter(jogador)
    self.pega = true
    coletadas = coletadas + 1
    log.info("Moedas: " .. coletadas)
    scene.playSound(self.som, self.x, self.y, self.z, 0.8)
    -- Sobe e encolhe por um instante antes de sumir (spawn + wait: sem travar o jogo).
    spawn(function()
        for passo = 1, 8 do
            self.entity:move(0, 0, 0.08)
            local s = 0.5 * (1 - passo / 10)
            self.entity:setScale(s, s, 0.08)
            wait()
        end
        self.entity:destroy()
    end)
end

return Moeda
