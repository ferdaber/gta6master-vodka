local trainer = gta6master.trainer

local names = trainer.list()
assert(type(names) == "table" and #names > 0, "trainer.list returned no options")
local seen = {}
for _, name in ipairs(names) do
    assert(type(name) == "string" and not seen[name], "duplicate trainer option " .. tostring(name))
    seen[name] = true
    assert(type(trainer.available(name)) == "boolean")
    local enabled = trainer.enabled(name)
    assert(type(enabled) == "boolean")
    -- Reasserting the current state never queues anything and always succeeds.
    assert(trainer.set(name, enabled) == true)
    if not enabled and not trainer.available(name) then
        local ok, err = trainer.set(name, true)
        assert(ok == nil and err:find("unavailable"), name .. ": " .. tostring(err))
    end
end
assert(seen.invincibility and seen.invisible and seen.never_wanted)

for _, call in ipairs({ trainer.available, trainer.enabled }) do
    local value, err = call("no_such_option")
    assert(value == nil and err:find("unknown"))
end
local ok, err = trainer.set("no_such_option", true)
assert(ok == nil and err:find("unknown"))
ok, err = trainer.set("invisible", 1)
assert(ok == nil and err:find("boolean"))

assert(seen.infinite_focus)
ok, err = trainer.set("invisible", true, 5)
assert(ok == nil and err:find("only an option name"), tostring(err))

-- The test host has no game, so tracker removal is unavailable and refused.
assert(trainer.tracker_pending() == false)
ok, err = trainer.remove_tracker()
assert(ok == nil and err:find("unavailable"), tostring(err))

-- Actions: every name is listed once, describes its arguments and reports availability.
local actions = trainer.actions()
assert(type(actions) == "table" and #actions > 40, "trainer.actions returned " .. #actions)
local action_seen = {}
for _, name in ipairs(actions) do
    assert(not action_seen[name], "duplicate trainer action " .. name)
    action_seen[name] = true
    assert(type(trainer.action_args(name)) == "string")
    local available = trainer.action_available(name)
    assert(type(available) == "boolean")
    if not available then
        ok, err = trainer.run(name)
        assert(ok == nil and err:find("unavailable"), name .. ": " .. tostring(err))
    end
end
assert(action_seen.restore_all and action_seen.teleport_to_waypoint and action_seen.spawn_vehicle and action_seen.remove_tracker)
for _, call in ipairs({ trainer.action_args, trainer.action_available, trainer.run }) do
    local value, message = call("no_such_action")
    assert(value == nil and message:find("unknown"))
end
-- Always-available actions validate their arguments before doing anything.
ok, err = trainer.run("delete_location")
assert(ok == nil and err:find("name must be a non%-empty string"), tostring(err))
ok, err = trainer.run("delete_location", "")
assert(ok == nil and err:find("name must be"), tostring(err))
-- Surplus arguments are refused, whether or not the action is available.
for _, name in ipairs({ "acquire_weapon", "spawn_vehicle" }) do
    ok, err = trainer.run(name, "anything", 100)
    assert(ok == nil and err == name .. " takes 1 argument", tostring(err))
end

-- Catalogues: the built-in weapon list is always there; unknown kinds are refused.
local weapons = trainer.catalog("weapons")
assert(type(weapons) == "table" and #weapons > 0)
for _, kind in ipairs({ "vehicles", "locations", "weather" }) do
    assert(type(trainer.catalog(kind)) == "table", kind)
end
ok, err = trainer.catalog("cars")
assert(ok == nil and err:find("catalog expects"))

gta6master.log("Trainer API smoke passed")
