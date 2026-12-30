-- tests/test_gen_compose.lua: the Compose table compiler rejects bad rules.
local T = require("tam_test")
local process = require("tam_test.process")

local S = T.suite("gen_compose")
local lua = os.getenv("LUA") or "lua5.5"

local function compile(text)
    local code, message, output
    T.with_tempdir(function(dir)
        process.write(dir .. "/rules", text)
        local result = process.run({ lua, "tools/gen-compose.lua", dir .. "/rules", dir .. "/out.h" })
        code, message = result.code, result.stderr
        if code == 0 then output = process.read(dir .. "/out.h") end
    end)
    return code, message, output
end

S.test("accepts every symbol form", function()
    local code, message, output = compile("# note\n\ncompose ' e -> é\ndead_ring space -> U+00B0\n")
    T.eq(code, 0, message)
    T.contains(output, "{ 3, { TRIGGER(Multi_key), 0x0027u, 0x0065u }, 0x00e9u }")
    T.contains(output, "{ 2, { TRIGGER(dead_abovering), 0x0020u }, 0x00b0u }")
end)

S.test("rejects bad rules", function()
    for _, case in ipairs({
        { "dead_acute e -> é\ndead_acute e -> e\n", "duplicates line 1" },
        { "compose a b -> x\ncompose a b c -> y\n", "never complete after line 1" },
        { "compose a b c -> y\ncompose a b -> x\n", "never complete after line 2" },
        { "compose -> x\n", "expected 2..4" },
        { "compose a b c d -> x\n", "expected 2..4" },
        { "compose a b\n", "expected 2..4" },
        { "dead_acute compose -> x\n", "invalid symbol 'compose'" },
        { "dead_acute ab -> x\n", "invalid symbol 'ab'" },
        { "dead_acute a -> dead_acute\n", "invalid result" },
        { "dead_acute a -> U+D800\n", "invalid result" },
        { "# only notes\n", "no rules" },
    }) do
        local code, message = compile(case[1])
        T.eq(code, 1, case[1])
        T.contains(message, case[2])
    end
end)

-- Letters beyond a-z, both cases, per alphabet.
local ALPHABETS = {
    Afrikaans = "áäéèêëíîïóôöúûüý", Albanian = "çë", Azerbaijani = "çəğıİöşü",
    Catalan = "àçèéíïòóúü·", Croatian = "čćđšž", Czech = "áčďéěíňóřšťúůýž",
    Danish = "æøå", Dutch = "áéëíïóöúü", Esperanto = "ĉĝĥĵŝŭ",
    Estonian = "äõöüšž", Faroese = "áðíóúýæø", Finnish = "åäöšž",
    French = "àâæçéèêëîïôœùûüÿ", German = "äöüßẞ", Guarani = "ãẽĩñõũỹ",
    Hungarian = "áéíóöőúüű", Icelandic = "áðéíóúýþæö", Igbo = "ịṅọụ",
    Irish = "áéíóú", Italian = "àèéìíîòóù", Kurdish = "çêîşû",
    Latvian = "āčēģīķļņšūž", Lithuanian = "ąčęėįšųūž", Maltese = "ċġħż",
    Norwegian = "æøåéèêóòôù", Pinyin = "āáǎàēéěèīíǐìōóǒòūúǔùǖǘǚǜü",
    Polish = "ąćęłńóśźż", Portuguese = "ãáàâçéêíõóôúü", Romanian = "ăâîșț",
    Sami = "áčđŋšŧž", Slovak = "áäčďéíĺľňóôŕšťúýž", Slovenian = "čšž",
    Spanish = "áéíñóúü¿¡", Swedish = "åäöé", Turkish = "çğıİöşü",
    Vietnamese = "àáảãạăằắẳẵặâầấẩẫậđèéẻẽẹêềếểễệìíỉĩịòóỏõọôồốổỗộơờớởỡợùúủũụưừứửữựỳýỷỹỵ",
    Welsh = "áàâäéèêëíìîïóòôöúùûüẃẁŵẅýỳŷÿ", Yoruba = "áàéèẹíìóòọṣúù",
}

S.test("types every Latin alphabet with the mark first", function()
    -- A letter first would mean Caps Lock in tam-pane's chord composer.
    local typed, capital = {}, {}
    for line in io.lines("layouts/compose") do
        local marks, letter, result = line:match("^compose (.-) ?(%S) +%-> (%S+)$")
        if marks and marks ~= "" and not marks:match("^%w") then
            typed[result] = true
            if letter:match("%l") then capital[marks .. letter:upper()] = line end
            if letter:match("%u") then capital[marks .. letter] = nil end
        end
    end
    for name, letters in pairs(ALPHABETS) do
        for _, cp in utf8.codes(letters) do
            local letter = utf8.char(cp)
            T.ok(typed[letter], name .. " cannot type " .. letter)
        end
    end
    -- The euro, cent and micro signs have no capital.
    for key, line in pairs(capital) do
        T.ok(line:match("€$") or line:match("¢$") or line:match("µ$"),
            "no capital for " .. key .. ": " .. line)
    end
end)

return S
