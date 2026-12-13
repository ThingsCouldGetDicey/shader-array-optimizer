import ctypes as c, pathlib, sys, struct, subprocess
lib=c.CDLL(sys.argv[1]); folder=pathlib.Path(sys.argv[2]); u=c.c_uint32; ptr=c.POINTER(u)
lib.shader_opt_candidate_v1.argtypes=[ptr,c.c_size_t,c.POINTER(ptr),c.POINTER(c.c_size_t)]
lib.shader_opt_candidate_v1.restype=c.c_int
lib.shader_opt_free_v1.argtypes=[ptr]; lib.shader_opt_free_v1.restype=None
for f in sorted(folder.glob('*.auto.candidate.spv')):
 src=folder/(f.name.replace('.auto.candidate','')); data=src.read_bytes(); expected=f.read_bytes()
 buf=(u*(len(data)//4)).from_buffer_copy(data); out=ptr(); n=c.c_size_t()
 status=lib.shader_opt_candidate_v1(buf,len(buf),c.byref(out),c.byref(n))
 if expected!=data:
  assert status==1 and n.value*4==len(expected) and c.string_at(out,n.value*4)==expected,src
  lib.shader_opt_free_v1(out)
 else: assert status==0 and not out and n.value==0,src
 assert bytes(buf)==data
invalid=(u*5)(0,0,0,0,0); out=ptr(); n=c.c_size_t(99)
assert lib.shader_opt_candidate_v1(invalid,5,c.byref(out),c.byref(n))==0 and not out and not n.value
assert lib.shader_opt_candidate_v1(invalid,4,c.byref(out),c.byref(n))==-1
print('Compiler ABI matches CLI on all automatic fixtures, invalid input fallback and ownership passed')
