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
- `set(file,name,folder,by,id)` adds an absolute folder or takes an empty string for none. The home folder, its ancestors and filesystem roots are refused. An agent can move a folder it assigned. Only a person can move one a person chose. Omit the ID except to import an existing one. Importing another ID for the same name keeps both IDs usable. `rename(file,id,name,by)` refuses another project's name.
- `merge(file,from,into)` transfers folders and keeps old IDs working. To take a project apart in one tool, loosen its items there and leave the shared name and folders alone. Show local projects and the one just created in the column. Offer all names in Move to project, local ones first.
- Reserve `remove(file,id)` for someone explicitly deleting the shared name. Warn that other tools may use it. The book doesn't track which ones. Neither merge nor removal edits another tool's files. Keep membership IDs unchanged for Undo, including IDs which no longer resolve.
- For persistent history use `remove_saved(file,id,path)?`. Choose a fresh filename in an existing private folder dedicated to this book. Under the book lock it saves a JSON `Removal` with the current `project` and `undo` before removing the project. An existing record returns `Taken`. A failed save leaves the project intact. After an interruption, read the book again. A record can exist even when removal never happened. If the project is absent, decode the record with `std.json.decode<auto.projects.Removal>(text)?` and pass its `undo` to `undo(file,change)?`.
- Merge and remove return an Undo. `set_with_undo` and `rename_with_undo` return a project and an Undo together. For another process, save the result of `std.json.encode(change)` privately and restore with `std.json.decode<auto.projects.Undo>(text)?`. It contains project names and folders. `undo(file,change)?` returns the opposite change for Redo. It fails with `Changed` if the affected projects have changed or a name, ID or folder needed by Undo is taken. Independent edits are preserved. Refresh before trying another action.

## On each system

`path()` chooses one UTF-8 JSON file per person. Give tests a private filename through `AUTO_PROJECTS_FILE` or pass one directly.

| System | File |
| --- | --- |
| Linux | `$XDG_DATA_HOME/Auto/projects.json`, by default `~/.local/share/Auto/projects.json` |
| Windows | `%LOCALAPPDATA%/Auto/projects.json` |
| macOS | `~/Library/Application Support/Auto/projects.json` |

The file has a version and an ordered list. Each row records its ID, display name, creation time in Unix milliseconds, who named it (`person`, `agent` or `initial`), folders, earlier IDs and who chose each folder. The entries of `folder_by` are in the same order as `folders`. Without this field all folders count as personal choices.

```json
{"version":1,"projects":[{"id":"p123456abcdef","name":"Garden","made":1767225600000,"by":"person","folders":["/work/garden"],"aliases":[],"folder_by":["person"]}]}
```

Writers hold the sibling lock `.projects.json.lock` from read through atomic replacement. Leave the lock file in place. An unreadable file or unknown version stops the write.
