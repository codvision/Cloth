-- Lâmpada com mau contato: a luz e o brilho tremem e às vezes apagam por um instante.

local LampadaPiscando = {
    properties = {
        chance_apagar = 0.4,  -- apagões por segundo, em média
        tremor = 0.25,        -- variação da intensidade (0 = firme)
    },
}

function LampadaPiscando:start()
    self.luz, self.alcance = self.entity:light()
    self.brilho = self.entity:emissive()
    self.apagada = 0
end

function LampadaPiscando:update(dt)
    if self.apagada > 0 then
        self.apagada = self.apagada - dt
        self.entity:setLight(0)
        self.entity:setEmissive(self.brilho * 0.05)
        return
    end
    if math.random() < self.chance_apagar * dt then
        self.apagada = 0.05 + math.random() * 0.15
    end
    local fator = 1 - self.tremor * math.random()
    self.entity:setLight(self.luz * fator)
    self.entity:setEmissive(self.brilho * fator)
end

return LampadaPiscando
