-- A Native that faults inside its handler must fail the call, not take the process down.
-- Test builds answer these two hashes themselves (src/lua_scripts.cpp, GTA6MASTER_TESTING):
-- the first adds two int32, the second reads an int32 through its pointer argument.
local native = gta6master.native
local add = "0x7E57000000000001"
local read_pointer = "0x7E57000000000002"
local add_signature = { args = { "int32", "int32" }, returns = "int32" }

local function queued(ok, request_or_error)
    assert(ok == true, request_or_error)
end

-- A call that returns normally gives its result as before.
queued(native.invoke(add, add_signature, { 40, 2 }, function(ok, sum)
    assert(ok == true and sum == 42, tostring(sum))

    -- A null pointer faults in the handler: the callback gets false and an error that names
    -- the Native and the exception code (access violation).
    queued(native.invoke(read_pointer, { args = { "pointer" }, returns = "int32" }, { 0 },
        function(fault_ok, message)
            assert(fault_ok == false, "the faulting Native reported success")
            assert(type(message) == "string", "no error message")
            assert(message:find("Native 0x7E57000000000002 faulted (0xC0000005); call skipped", 1, true), message)
            assert(message:find("lock", 1, true), message)

            -- The process survived, and later calls still work.
            queued(native.invoke(add, add_signature, { -5, 8 }, function(again_ok, again_sum)
                assert(again_ok == true and again_sum == 3, tostring(again_sum))
                gta6master.log("Native fault smoke passed")
            end))
        end))
end))
