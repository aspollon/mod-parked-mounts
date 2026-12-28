-- Parked Mounts: two buttons under the target frame while your own waiting mount is the target: name it, send it home.
-- The realm says whose mount it is ("PMOUNT who <guid>" asked by addon whisper to oneself, answered for the owner only)
-- and does the rest through the module's own commands (.mount name, .mount home).

local ENTRY = 9905100
local PREFIX = "PMOUNT"

local TEXT = {
  enUS = { name = "Name", home = "Send home", ask = "What is your mount called?", clear = "No name",
           tip = "Left-click: name it or send it home", ride = "Right-click: ride" },
  deDE = { name = "Benennen", home = "Heimschicken", ask = "Wie heißt dein Reittier?", clear = "Kein Name",
           tip = "Linksklick: benennen oder heimschicken", ride = "Rechtsklick: aufsteigen" },
}
local L = TEXT[GetLocale()] or TEXT.enUS

local mine = {}      -- guid -> its name ("" without one); false: asked, no answer (someone else's)

local function mountGuid(unit)
  local guid = UnitExists(unit) and not UnitIsPlayer(unit) and UnitGUID(unit)
  if guid and #guid >= 18 and tonumber(guid:sub(7, 12), 16) == ENTRY then return guid:upper() end
end

local function ask(guid)
  if mine[guid] == nil then mine[guid] = false end
  SendAddonMessage(PREFIX, "who\t" .. guid, "WHISPER", UnitName("player"))
end

local function command(text) SendChatMessage(".mount " .. text, "SAY") end

local function rename(name)
  command("name " .. (name or ""))
  local guid = mountGuid("target")
  if guid then ask(guid) end
end

StaticPopupDialogs["PARKEDMOUNTS_NAME"] = {
  text = L.ask, button1 = ACCEPT, button2 = CANCEL, button3 = L.clear,
  hasEditBox = 1, maxLetters = 24, timeout = 0, whileDead = 1, hideOnEscape = 1,
  OnShow = function(self)
    local guid = mountGuid("target")
    local box = self.editBox or _G[self:GetName() .. "EditBox"]
    box:SetText(guid and mine[guid] or "")
    box:HighlightText()
    box:SetFocus()
  end,
  OnAccept = function(self)
    local box = self.editBox or _G[self:GetName() .. "EditBox"]
    local name = strtrim(box:GetText() or "")
    if name ~= "" then rename(name) end
  end,
  OnAlt = function() rename("") end,
  EditBoxOnEnterPressed = function(self)
    local name = strtrim(self:GetText() or "")
    if name ~= "" then rename(name) end
    self:GetParent():Hide()
  end,
  EditBoxOnEscapePressed = function(self) self:GetParent():Hide() end,
}

local bar = CreateFrame("Frame", "ParkedMountsBar", UIParent)
bar:SetWidth(186); bar:SetHeight(22)
bar:Hide()

local function button(name, text, x, onClick)
  local b = CreateFrame("Button", name, bar, "UIPanelButtonTemplate")
  b:SetWidth(90); b:SetHeight(22)
  b:SetPoint("TOPLEFT", x, 0)
  b:SetText(text)
  b:SetScript("OnClick", onClick)
end
button("ParkedMountsNameButton", L.name, 0, function() StaticPopup_Show("PARKEDMOUNTS_NAME") end)
button("ParkedMountsHomeButton", L.home, 96, function() command("home") end)

local function update()
  local guid = mountGuid("target")
  if guid and mine[guid] then
    bar:ClearAllPoints()
    if TargetFrame and TargetFrame:IsShown() then
      -- side by side under the bars, left of the portrait and its level badge; below the auras when it has any
      local down = 0
      for _, aura in ipairs({ TargetFrameBuff1 or false, TargetFrameDebuff1 or false }) do
        if aura and aura:IsShown() then down = down + 26 end
      end
      if TargetFrame.hbArt then   -- Hearthbound UI's own frame
        bar:SetPoint("TOPLEFT", TargetFrame.hbArt, "BOTTOMLEFT", 12, -2 - down)
      else
        bar:SetPoint("TOPLEFT", TargetFrame, "BOTTOMLEFT", 5, 30 - down)
      end
    else
      bar:SetPoint("BOTTOM", UIParent, "BOTTOM", 0, 220)
    end
    bar:SetFrameStrata("MEDIUM")
    bar:Show()
  else
    bar:Hide()
    StaticPopup_Hide("PARKEDMOUNTS_NAME")
  end
end

local events = CreateFrame("Frame")
events:RegisterEvent("PLAYER_TARGET_CHANGED")
events:RegisterEvent("UPDATE_MOUSEOVER_UNIT")
events:RegisterEvent("CHAT_MSG_ADDON")
events:SetScript("OnEvent", function(_, event, prefix, message)
  if event == "PLAYER_TARGET_CHANGED" then
    local guid = mountGuid("target")
    if guid and not mine[guid] then ask(guid) end
    update()
  elseif event == "UPDATE_MOUSEOVER_UNIT" then
    local guid = mountGuid("mouseover")
    if guid and mine[guid] == nil then ask(guid) end
  elseif event == "CHAT_MSG_ADDON" and prefix == PREFIX and message then
    local guid, name = message:match("^own\t(%S+)\t(.*)$")
    if guid then
      mine[guid:upper()] = name
      update()
    end
  end
end)

GameTooltip:HookScript("OnTooltipSetUnit", function(self)
  local _, unit = self:GetUnit()
  local guid = unit and mountGuid(unit)
  if guid and mine[guid] then
    self:AddLine(L.ride, 0.6, 0.8, 0.6)
    self:AddLine(L.tip, 0.6, 0.8, 0.6)
    self:Show()
  end
end)
