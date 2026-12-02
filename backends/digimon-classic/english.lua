-- Translate the LCD menu at presentation time. The ROM shares bitmap data
-- between menus and sprites, so modifying bitmap operands can damage the egg.
local status_labels = {
    ["00000000122048007d7444001022f4003c445000520e500052149000"] = "HUNGER",
    ["00000000122048003d7444001022f4003c445000520e500052149000"] = "HUNGER",
    ["00000000108110023c811104088111c83e80911004a013884cd42544"] = "STRENGTH",
    ["000000002004400879244410211447205d12444041004e2041009510"] = "DP",
    ["400391004040111c407391624044490240e041024550820438d30418"] = "WIN",
}
local feeding_labels = "000000009000f9f800209000201000201000f8e000080000141c21ebc041225ccd224941224841424842"

-- Each column is a five-dot glyph, least significant bit at the top.
local glyphs = {
    D = {31,17,14}, E = {31,21,17}, F = {31,5,1}, G = {14,17,29},
    H = {31,4,31}, I = {17,31,17}, N = {31,2,31}, O = {14,17,14},
    P = {31,5,2}, R = {31,5,26}, S = {18,21,9}, T = {1,31,1},
    U = {15,16,15}, W = {31,12,31},
}
-- Left-to-right columns of the original 32 by 16 LCD matrix.
local segments = {
    20,21,22,23,24,25,26,27,29,30,31,32,33,34,35,36,
    19,18,17,16,15,14,13,12,8,7,6,5,4,3,2,1,
}

local function classic_english_pixels(by_name)
    local pixels = {}
    for y = 0, 15 do
        for x, segment in ipairs(segments) do
            local index = by_name[("%d.%d"):format(15-y, segment)]
            if not index then return end
            pixels[y*32+x] = index
        end
    end
    return pixels
end

local function classic_english_frame(bits, pixels)
    local function signature(first_y, first_x)
        local chunks = {}
        local format = first_x == 1 and "%08x" or "%06x"
        for y = first_y, first_y + 6 do
            local row = 0
            for x = first_x, 32 do
                row = (row << 1) | (bits[pixels[y*32+x]] == "1" and 1 or 0)
            end
            chunks[#chunks+1] = format:format(row)
        end
        return table.concat(chunks)
    end
    local function replace(first_y, first_x, label, rows)
        for y = first_y, first_y + rows - 1 do
            for x = first_x, 32 do bits[pixels[y*32+x]] = "0" end
        end
        for position = 1, #label do
            local letter = label:sub(position, position)
            local columns = label == "PROTEIN" and letter == "I" and {31} or glyphs[letter]
            for _, column in ipairs(columns) do
                for y = 0, 4 do
                    if column & (1 << y) ~= 0 then bits[pixels[(first_y+y+1)*32+first_x]] = "1" end
                end
                first_x = first_x + 1
            end
            first_x = first_x + 1
        end
    end
    local status = status_labels[signature(0, 1)]
    if status then
        replace(0, 1, status, 8)
    elseif signature(0, 9) .. signature(8, 9) == feeding_labels then
        -- The original arrow occupies the first seven columns in either row.
        replace(0, 9, "FOOD", 8)
        replace(8, 8, "PROTEIN", 8)
    end
end
