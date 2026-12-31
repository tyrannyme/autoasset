# Commands

![Blood 0.0.28](https://shieldcn.dev/badge/Blood_0.0.28.svg?variant=branded&size=xs)

Use one list of operations to parse command lines and MCP calls, write help and offer a short guide.

## The smallest example

Add `Dep { name: "auto.command", caps: [.Fs] }` to the dependencies of a package named `desk` with the Stdio and Fs capabilities.

```blood
namespace desk

pub fn main() fails { std.sys.IoError } {
    provide { std.sys.Host } {
        let book = auto.command.Book { name:"desk", start:"desk list" }
        std.sys.Stdio.write_out(auto.command.guide(book).text)?
    }
}
```

For a working server see [shelf](../../examples/shelf/main.blood) and its [manifest](../../examples/shelf/package.blood). Run `tools/build shelf`, then `build/shelf guide`. Run `tools/test auto.command` for the package and `tests/run command` for a real stdio session.

## What to know

- [Commands](../../docs/autobody/commands.md) gives the rules for a first job and for returning to work.
- Add an `Operation` to the book. Use one word per name. Reserve `guide`, `help`, `mcp`, `--json`, `--text` and `--help`. An alias accepts an old spelling without adding it to the menu. Keep previously advertised MCP tools registered in the host.
- `Field` takes string, integer, number, boolean, object or array. Pass an object or array as one JSON argument. Use `--flag=value` for a value starting with two dashes. After `--`, words are literal. A positional field also accepts its named flag.
- Use `from_cli` or `from_mcp` to get a ready answer or a call with named, typed inputs. Parse failures carry a `Problem`. Use `problems` for one or many findings. The host owns the work, storage, checks and undo. It can keep its parser and use just `nearest`, `guide`, `tools` or `welcome`.
- `render(answer,true)` writes one JSON object with `ok`, `text`, `data`, `omitted` and `errors`. Use `wants_json` even on failure. Each error gives `code`, `message`, `places` and `next`.
- Call `welcome` for a new folder with the command name and the project's style reference. It returns false if AGENTS.md already exists.

## What to know per system

The package uses Blood's standard library on Linux, macOS and Windows. Only `welcome` needs file access. The example uses Blood's MCP and stdio packages. Reserve stdout for protocol messages when serving MCP.
