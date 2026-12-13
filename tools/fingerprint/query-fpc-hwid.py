import frida,json
remote=frida.get_device_manager().add_remote_device('127.0.0.1:27043')
pids=[p for p in remote.enumerate_processes() if 'biometrics.fingerprint@2.1' in p.name]
if len(pids)!=1:raise RuntimeError('Expected one fingerprint HAL')
s=remote.attach(pids[0].pid)
try:
 js=s.create_script('''
 rpc.exports={query(){
   const m=Process.getModuleByName('fingerprint.fpc.so');
   const open=new NativeFunction(m.getExportByName('fpc_tac_open'),'pointer',[]);
   const alloc=new NativeFunction(m.getExportByName('fpc_tac_alloc_shared'),'pointer',['pointer','uint']);
   const transfer=new NativeFunction(m.getExportByName('fpc_tac_transfer'),'int',['pointer','pointer']);
   const free=new NativeFunction(m.getExportByName('fpc_tac_free_shared'),'void',['pointer']);
   const close=new NativeFunction(m.getExportByName('fpc_tac_release'),'void',['pointer']);
   const tac=open();if(tac.isNull())throw new Error('fpc_tac_open failed');
   let shm=ptr(0);
   try {
     shm=alloc(tac,112);if(shm.isNull())throw new Error('alloc_shared failed');
     const data=shm.readPointer();const len=shm.add(8).readU32();
     data.writeByteArray(new Uint8Array(len));
     data.writeU32(10);data.add(4).writeU32(6);
     const status=transfer(tac,shm);
     const result={module:10,command:6,transport_status:status,shared_size:len};
     if(status===0){
       const hw=data.add(8).readU16();
       result.hardware_id='0x'+hw.toString(16);
       result.device_id='0x'+(hw&0xff00).toString(16);
       result.factory='0x'+(hw&0xf0).toString(16);
       result.revision=hw&15;
     }
     return result;
   }finally{if(!shm.isNull())free(shm);close(tac);}
 }};
 ''')
 js.load();print(json.dumps(js.exports_sync.query(),indent=2))
finally:s.detach()
