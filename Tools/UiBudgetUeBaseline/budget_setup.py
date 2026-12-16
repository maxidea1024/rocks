# UE 5.8 editor UI baseline for Rocks UiToolkit chapter 50 (UB1).
# Spawns 10000 actors (Outliner), selects one (Details), writes 10000 log lines (Output Log),
# waits for the gate file (the host resizes the main window to a 1920x1080 client first),
# warms up 120 frames, then marks 600 measured frames with the trace region UiBudget and quits.
import os
import unreal

ACTORS = 10000
LOG_LINES = 10000
WARMUP_FRAMES = 120
MEASURED_FRAMES = 600
PROJECT_DIR = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
GATE_FILE = os.path.join(PROJECT_DIR, "measure.gate")
DONE_FILE = os.path.join(PROJECT_DIR, "measure.done")

# -ExecutePythonScript는 스크립트가 끝나면 에디터를 닫는다(EditorPythonExecuter.cpp) — 측정이 끝날 때까지 살려 둔다.
unreal.EditorPythonScripting.set_keep_python_script_alive(True)

state = {"phase": "setup", "frame": 0}


def run(command):
    unreal.SystemLibrary.execute_console_command(None, command)


def setup():
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    first = None
    for index in range(ACTORS):
        actor = actors.spawn_actor_from_class(unreal.TargetPoint, unreal.Vector(index * 10.0, 0.0, 0.0))
        if first is None:
            first = actor
    actors.set_selected_level_actors([first])
    for index in range(LOG_LINES):
        unreal.log("Budget line {}".format(index))
    unreal.log("UiBudget setup done")


def tick(delta_seconds):
    phase = state["phase"]
    if phase == "setup":
        setup()
        state["phase"] = "gate"
        return
    if phase == "gate":
        if os.path.exists(GATE_FILE):
            state["phase"] = "warm"
            state["frame"] = 0
        return
    state["frame"] += 1
    if phase == "warm" and state["frame"] >= WARMUP_FRAMES:
        run("Trace.RegionBegin UiBudget")
        state["phase"] = "measure"
        state["frame"] = 0
    elif phase == "measure" and state["frame"] >= MEASURED_FRAMES:
        run("Trace.RegionEnd UiBudget")
        state["phase"] = "done"
        state["frame"] = 0
    elif phase == "done" and state["frame"] >= 10:
        with open(DONE_FILE, "w") as handle:
            handle.write("done\n")
        unreal.EditorPythonScripting.set_keep_python_script_alive(False)
        unreal.SystemLibrary.quit_editor()


unreal.register_slate_post_tick_callback(tick)
