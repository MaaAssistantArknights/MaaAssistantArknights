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

user_json_path = task_paths["CN"] / "UiTheme" / "User.json"
template_base_path = task_paths["CN"] / ".." / "template" / "UiTheme"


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

    # 移除 User.json
    if user_json_path.exists():
        print("Removing", user_json_path)
        user_json_path.unlink()

    # 移除 template/UiTheme/User* 文件夹及其内容
    if template_base_path.exists():
        for user_dir in template_base_path.glob("User*"):
            if user_dir.is_dir():
                print("Removing directory", user_dir)
                shutil.rmtree(user_dir)

    # 重新生成 User.json
    user_data = {}
    for i in tasks:
        if "crop_doc" not in tasks[i]:
            continue

        default_temp_name = tasks[f"{i.split('-Entry')[0]}Default"].get("template", "")[
            0
        ]
        template_rel = default_temp_name.split("Default/")[-1]

        for user_index in range(10):
            user_data[f"{i.split('-Entry')[0]}User{user_index}"] = {
                "baseTask": f"{i.split('-Entry')[0]}Default",
                "template": f"Default/{template_rel}",
            }

    user_json_path.parent.mkdir(parents=True, exist_ok=True)
    with user_json_path.open("w", encoding="utf-8") as f:
        json.dump(user_data, f, ensure_ascii=False, indent=4)
    print("Generated", user_json_path)
