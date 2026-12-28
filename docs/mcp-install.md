# For an agent: MCP

`tist.exe mcp` lets an agent see and steer a running trance over the Model Context Protocol, on standard input and output.

## Set it up

Give your MCP host this server, with the full path to where `tist.exe` is:

```json
{ "command": "C:\\trance\\tist.exe", "args": ["mcp"] }
```

`trance.exe` has to be in the same folder if the agent is to start it. A player that an agent starts is hidden and silent until the agent, or you with the tray icon, shows it. For a player on another computer, pair with it once
([how](controls.md#from-another-computer)), and then:

```json
{ "command": "C:\\trance\\tist.exe", "args": ["at", "living-room", "mcp"] }
```

There an agent has the same limits as any other remote: no opening of folders, no quitting, and saving only if the person
at the player allows it.

## The three tools

| Tool | What it does |
|---|---|
| `look` | The whole show as JSON: every setting, the pattern and themes on screen, what can be steered and how far, whether the next theme is still loading, and problems. With `pattern`, the text of that pattern. With `guide`, how to write one. |
| `change` | `show`: any settings, in the shape `look` gives them; `null` takes a value back to what the file says. `over`: seconds to take, up to an hour for the inputs of the pattern. `play`: a pattern by name or as text. `drone`: one of the eight by name. `next`: the next theme. Also `open`, `reset`, `save` and `quit`. |
| `see` | A picture of the screen, at most 1200 pixels on a side. |

Changes show at once and are not written to disk unless `save` is passed. Unknown settings, themes and patterns are refused
with the nearest name, a number out of range with the range, and a mistake in a pattern with its line and what to write.

With several players on one computer, each tool takes `player`: a number or part of a folder, as `look` lists them.

## What was tested

The protocol was tested by driving the program directly, for the revisions 2024-11-05, 2025-03-26, 2025-06-18 and
2025-11-25. The revision without a handshake is not served. It has not been tried with every host.
