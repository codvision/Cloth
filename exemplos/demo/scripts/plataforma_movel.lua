-- Plataforma que vai e volta. Use num objeto com "Corpo físico" cinemático: assim ela
-- carrega o jogador e empurra caixas no caminho.

local PlataformaMovel = {
    properties = {
        distancia = 3.0,   -- metros para cada lado do ponto inicial
        periodo = 4.0,     -- segundos de uma ida e volta completa
        vertical = false,  -- true: sobe e desce em vez de ir para os lados
    },
}

function PlataformaMovel:start()
    self.x, self.y, self.z = self.entity:position()
end

function PlataformaMovel:update(dt)
    -- Seno: acelera e freia suave nas pontas.
    local fase = scene.time() / self.periodo * 2 * math.pi
    local deslocamento = math.sin(fase) * self.distancia
    if self.vertical then
        self.entity:setPosition(self.x, self.y, self.z + deslocamento) -- Z é a altura
    else
        self.entity:setPosition(self.x + deslocamento, self.y, self.z)
    end
end

return PlataformaMovel
