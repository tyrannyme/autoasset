# auto.projects

Share a project across tools. A project can have many folders. Each tool keeps its own items and the ID of the project each belongs to.

```blood
namespace projects
pub fn main() -> u8 fails { std.sys.IoError } {
    provide { std.sys.Host } {
        let args = std.os.args()
        let file = auto.projects.path()
        let rows = try { auto.projects.command(file,args,"","person")? } catch { _ => return 2 }
        std.sys.Stdio.write_out("${std.json.encode(rows)}\n")?
        0
    }
}
```

Run `just try projects list`. A tool accepts `project list`, `project set NAME` and `project rename ID_OR_NAME NAME`. Pass the words after `project` to `command`. Set returns an existing project or creates one. Set and rename each return one row. Use its ID to store the selection.

In your package use `Dep { name: "auto.projects", caps: [.Env, .Fs, .Clock, .Random] }`.

## Good to know

- Read once with `read(file)?`. A missing file is an empty book. Compare `stamp(file)?` with `book.stamp` on focus and once a second while open. Read again if different.
- `book.list()` gives all projects. `book.resolve(id_or_name)` checks IDs, including merged IDs, then names ignoring case. `book.infer(absolute_folder,choice)` uses the person's explicit choice first. Leave it empty for an agent to follow the closest enclosing folder. Pass normalized absolute paths from the same filesystem, resolving symlinks before use.
- `set(file,name,folder,by,id)` adds an absolute folder or takes an empty string for none. Only a person can move a claimed folder. Omit the ID except to import an existing one. Importing another ID for the same name keeps both IDs usable. `rename(file,id,name,by)` refuses another project's name.
- `merge(file,from,into)` transfers folders and keeps old IDs working. `remove(file,id)` takes the project apart. Neither touches a tool's own files. Keep membership IDs unchanged for Undo, including IDs which no longer resolve.
- Both return an Undo. `set_with_undo` and `rename_with_undo` return a project and an Undo together. Keep these in the window. `undo(file,change)?` returns the opposite change for Redo. It fails with `Changed` if the book has been edited since. Refresh before trying another action.

## On each system

`path()` chooses one UTF-8 JSON file per person. Give tests a private filename through `AUTO_PROJECTS_FILE` or pass one directly.

| System | File |
| --- | --- |
| Linux | `$XDG_DATA_HOME/Auto/projects.json`, by default `~/.local/share/Auto/projects.json` |
| Windows | `%LOCALAPPDATA%/Auto/projects.json` |
| macOS | `~/Library/Application Support/Auto/projects.json` |

The file has a version and an ordered list. Each row records its ID, display name, creation time in Unix milliseconds, who named it (`person`, `agent` or `initial`), folders and earlier IDs.

```json
{"version":1,"projects":[{"id":"p123456abcdef","name":"Garden","made":1767225600000,"by":"person","folders":["/work/garden"],"aliases":[]}]}
```

Writers hold the sibling lock `.projects.json.lock` from read through atomic replacement. Leave the lock file in place. An unreadable file or unknown version stops the write.
