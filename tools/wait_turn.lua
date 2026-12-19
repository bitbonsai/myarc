-- Start before sending a follow-up. Wait for 'ready' on stderr first.
local target = assert(os.getenv("WATCH_BLOCK"), "Set WATCH_BLOCK")
local followup = rex.args.followup == true
local working = false

local function finish(result)
  print(rex.json.encode(result))
  rex.stop()
end

local function status(record)
  if not record then return end
  local state = record.state
  if state == "working" then working = true end
  if state == "done" or state == "blocked" or state == "failed"
      or state == "error" or (working and state == "idle") then
    finish({ event = "program_status", state = state, msg = record.msg or "" })
  end
end

rex.on("terminal.program_status_changed", function(ctx, ev)
  if ctx.block_id == target then status(ev.record) end
end)

rex.on("terminal.child_exited", function(ctx, ev)
  if ctx.block_id == target then
    finish({ event = "child_exited", exit_code = ev.exit_code })
  end
end)

-- A fresh tab may already be blocked. On a follow-up the snapshot
-- belongs to the previous turn, so only listen for new events.
if not followup then
  local result = assert(rex.block(target):program_status{})
  for _, record in ipairs(result.records or {}) do status(record) end
end
io.stderr:write("ready\n")
io.stderr:flush()
