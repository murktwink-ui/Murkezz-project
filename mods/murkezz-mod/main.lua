-- Lua script of the Murkezz-Mod (docs/module-mods.md, "Lua-API"). The engine applies the mod's data
-- (texts, Weapon.csv); this script is the script layer on top: it logs the start of a session and counts
-- the frames and the game time, rolling the engine's random number generator.
--
-- The engine offers two events (engine.register_handler): on_game_start (the session begins) and
-- on_frame(dt) (each rendered frame while the game runs, dt in seconds of game time). dt is the same
-- frame time the game logic uses, so this script, like the game, depends on the frame rate.
--
-- There is no io, os, debug or require and no math.random in mods: the sandbox provides string, table,
-- math (without random), utf8 and coroutine, and engine.random is the only source of randomness. The
-- script changes nothing in the game; it only writes to sacred.log ("Mod <Name>: ...").
local frames = 0
local seconds = 0

-- Frames and game time counted since the session started.
-- Log a line every 600 frames (10 s at the fixed 60 fps of the test script).
local report_every = 600

engine.register_handler("on_game_start", function()
  engine.log("session start (api " .. engine.api .. "), roll: " .. engine.random(1, 6))
end)

engine.register_handler("on_frame", function(dt)
  frames = frames + 1
  seconds = seconds + dt
  if frames % report_every == 0 then
    engine.log(string.format("%d frames in %.1f s, roll: %d", frames, seconds, engine.random(1, 6)))
  end
end)
