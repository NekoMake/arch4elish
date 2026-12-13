import struct,pathlib
b=pathlib.Path('/tmp/elish-fp-debug/gfenu.elf').read_bytes()
ph=[struct.unpack_from('<8I',b,52+i*32) for i in range(8)]
def off(v):
 for p in ph:
  if p[0] in (1,2) and p[2]<=v<p[2]+p[4]:return p[1]+v-p[2]
 raise ValueError(hex(v))
def word(v): return struct.unpack_from('<I',b,off(v))[0]
nb,n=struct.unpack_from('<II',b,off(0x4b4a68))
sy=off(0x4b71d8);st=off(0x4bc0a8)
symbols=[]
for i in range(n):
 name,val,sz,info,other,ndx=struct.unpack_from('<IIIBBH',b,sy+i*16)
 end=b.find(b'\0',st+name);s=b[st+name:end].decode(errors='replace')
 symbols.append((val,sz,ndx,s))
if __name__=='__main__':
 for val,sz,ndx,s in symbols:
  if any(x in s.lower() for x in ['spi','config','detect_sensor','ta_init','init_global']):print(hex(val),sz,ndx,s)
 for pc,lit in [(0x3994e,0x399d0),(0x39950,0x399d4)]:
  addr=pc+4+word(lit)
  print('literal',hex(lit),'address',hex(addr),'value',hex(word(addr)))
