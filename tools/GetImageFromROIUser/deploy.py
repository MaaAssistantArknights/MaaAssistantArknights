import json
import shutil
from pathlib import Path

project_base_path = Path(__file__).parent.parent.parent
task_paths = {
    "CN": project_base_path / "resource" / "tasks",
    "twxy": project_base_path / "resource/global/txwy/resource/tasks",
    "YoStarEN": project_base_path / "resource/global/YoStarEN/resource/tasks",
    "YoStarJP": project_base_path / "resource/global/YoStarJP/resource/tasks",
    "YoStarKR": project_base_path / "resource/global/YoStarKR/resource/tasks",
}

task_files = task_paths["CN"].glob("UiTheme/*.json")

dst_path = Path(__file__).parent / "dst"
template_base_path = task_paths["CN"] / ".." / "template" / "UiTheme"
user_json_path = task_paths["CN"] / "UiTheme" / "User.json"


if __name__ == "__main__":
    # 获取 tasks
    tasks = {}
    for task_file in task_files:
        print("Processing task file:", str(task_file))
        with task_file.open("r", encoding="utf-8") as f:
            task_data = json.load(f)

        crop_doc = task_data.get("crop_doc", {})
        for name, task in task_data.items():
            if name == "crop_doc":
                continue
            if crop_doc:
                task.setdefault("crop_doc", crop_doc)
            tasks[name] = task

    # 查看 dst 下符合 User* 的文件夹
    user_dirs = []
    if dst_path.exists():
        for user_dir in dst_path.glob("User*"):
            if user_dir.is_dir():
                suffix = user_dir.name[len("User") :]
                if suffix.isdigit() and 0 <= int(suffix) <= 9:
                    user_dirs.append(user_dir)

    print("Found User directories:", [d.name for d in user_dirs])

    # 加载 User.json
    if not user_json_path.exists():
        print("User.json not found, nothing to deploy")
        raise SystemExit(0)

    with user_json_path.open("r", encoding="utf-8") as f:
        user_data = json.load(f)

    for i in tasks:
        if "crop_doc" not in tasks[i]:
            continue

        default_temp_name = tasks[f"{i.split('-Entry')[0]}Default"].get("template", "")[
            0
        ]
        template_rel = default_temp_name.split("Default/")[-1]

        for user_dir in user_dirs:
            source_file = user_dir / template_rel
            if not source_file.exists():
                print(f"Skip {source_file}, not found")
                continue

            target_dir = template_base_path / user_dir.name
            target_dir.mkdir(parents=True, exist_ok=True)
            target_file = target_dir / template_rel
            target_file.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source_file, target_file)
            print("Copied", source_file, "->", target_file)

            key = f"{i.split('-Entry')[0]}User{user_dir.name[len('User') :]}"
            if key in user_data:
                user_data[key]["template"] = f"{user_dir.name}/{template_rel}"
                print("Updated template for", key)
            else:
                print(f"Warning: key {key} not found in User.json")

    with user_json_path.open("w", encoding="utf-8") as f:
        json.dump(user_data, f, ensure_ascii=False, indent=4)
    print("Updated", user_json_path)
