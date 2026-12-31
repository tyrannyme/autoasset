# auto.command

A command line and an MCP server from one list of what your tool can do. The help, a short guide, spelling hints and clear errors come with it.

```blood
namespace shout
// One command. Try: shout say hello, shout say, shout sya hello, shout guide
fn book() -> auto.command.Book {
    auto.command.Book { name: "shout", start: "shout say hello", operations: [
        auto.command.Operation { name: "say", about: "Say a word loudly.", fields: [
            auto.command.Field { name: "word", about: "What to say", required: true, positional: true }
        ] }
    ] }
}
fn answer(move asked: Result<auto.command.Request,auto.command.Problem>) -> auto.command.Answer {
    match move asked {
        .Ok(.Run(call)) => auto.command.Answer { text: "${call.string("word").upper()}!" }
        .Ok(.Reply(a)) => move a                              // help, the guide, or what was missing
        .Err(e) => auto.command.problems([move e])
    }
}
pub fn main() -> u8 fails { std.sys.IoError } {
    provide { std.sys.Host } {
        let args = std.os.args()
        let a = answer(try auto.command.from_cli(book(),args))
        std.sys.Stdio.write_out("${auto.command.render(a,auto.command.wants_json(args))}\n")?
        if a.ok { 0 } else { 2 }
    }
}
```

`just try shout say hello` builds it and runs it.

In your package: `Dep { name: "auto.command", caps: [.Fs] }`

[The shelf example](../../examples/shelf/main.blood) serves the same list over MCP too: `just window shelf guide` shows it. [Commands](../../docs/autobody/commands.md) says what makes a
command easy to start with and to come back to.

## Good to know

- `guide`, `help`, `mcp`, `--json`, `--text` and `--help` are taken. Your own commands are one word each.
- A field is a `string`, `integer`, `number`, `boolean`, `object` or `array`. The last two are written as JSON. For a value that starts with two dashes, write `--flag=value`. After `--`
  every word is taken as it is.
- With `--json` the answer is one object: `ok`, `text`, `data`, `omitted` and `errors`. Each error has a `code`, a `message`, the `places` it is about and what to try `next`.
- `aliases` keeps an old name working without showing it.
- The work is yours: the package reads what was asked and writes the answer. Keep standard output free of anything else while you serve MCP.
- `welcome` writes three lines on how to begin into the `AGENTS.md` of a new folder. It leaves an existing one alone.

## On each system

The same everywhere. Only `welcome` touches a file.
