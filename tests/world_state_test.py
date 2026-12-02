from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temp:
    out=Path(temp)/'world-state-test'
    subprocess.run([*COMPILER,*PLATFORM_FLAGS,'-O1','-Wall','-Wextra','-I',str(ROOT/'upstream/recomp/host'),
                    str(ROOT/'tests/world_state_test.c'),*LIBRARIES,'-o',str(out)],check=True)
    result=subprocess.run([str(out)],capture_output=True,text=True,check=True)
    print(result.stdout,end='',flush=True)
