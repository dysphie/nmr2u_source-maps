-- hands mod.dll what the host says about the map, in pieces it can read
local n = math.floor(GetTime() * 1000)

On("message", function(e)
    if string.sub(e.text, 1, 12) ~= "source-maps\n" then return end
    local text, at = e.text, 13
    while at <= #text do
        local to = math.min(#text, at + 939)
        if to < #text then
            while to > at and string.sub(text, to, to) ~= "\n" do to -= 1 end
        end
        n += 1
        Share("source-maps.in." .. n % 64, string.format("%d\n", n) .. string.sub(text, at, to))
        at = to + 1
    end
end)
