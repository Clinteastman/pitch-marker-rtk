# PlatformIO pre-build step: gzip the phone page into src/web_assets.h.
# The page folder is sim/web/ unless PITCHRTK_WEB_DIR says otherwise.
import os
import sys

Import("env")  # noqa: F821  (provided by PlatformIO)

project = env.subst("$PROJECT_DIR")  # noqa: F821
sys.path.insert(0, os.path.join(project, "tools"))
import embed_web  # noqa: E402

src = os.environ.get("PITCHRTK_WEB_DIR") or os.path.join(project, "..", "sim", "web")
embed_web.build(os.path.normpath(src), os.path.join(project, "src", "web_assets.h"))
