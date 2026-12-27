from pathlib import Path
import os,resource,subprocess
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
os.environ['NEO98_CPU']='fex'
tests={name:[[]] for name in 'cpu_bound cpu_code_flush cpu_code_release cpu_dual_unmap cpu_mixed_page cpu_nested_run cpu_page_rights cpu_reserved_opcodes cpu_ring_alias cpu_segment_load cpu_self_patch'.split()}
tests.update(fex_branch_cache=[[8192],[1048576]],fex_code_placement=[[o,w] for o in [256,4080,4088,4096,8448,16376] for w in [0,1]],fex_data_placement=[[i] for i in range(8)])
failed=0
for name,cases in tests.items():
 for args in cases:
    cmd=['build/check/test_'+name,*map(str,args)]
    try:
        ret=subprocess.run(cmd,capture_output=True,timeout=15)
        print(name,args,ret.returncode,(ret.stdout+ret.stderr).decode(errors='replace').strip().split('\n')[-1][:180],flush=True)
        failed+=ret.returncode!=0
    except subprocess.TimeoutExpired:
        print(name,args,'timeout',flush=True)
        failed+=1
raise SystemExit(bool(failed))
