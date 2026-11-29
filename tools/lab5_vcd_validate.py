"""Validate the actual UART against a streaming VCD decode without loading all edges."""
from pathlib import Path
import hashlib,re,json,sys,statistics
r=Path(sys.argv[1]);v=r/'stand/capture.vcd';j=next((r/'result').glob('*result.json'));out=json.loads(j.read_text());raw=(r/'result/uart.raw').read_bytes()
bit=1e9/115200;names={};pins={};samples=bytearray();times=[];current=0;prev=1;start=None;pos=0;value=0;counts={};ends={};active=False
digest=hashlib.sha256()
def advance(t):
 global start,pos,value
 if start is None:return
 while pos<=9 and start+(pos+.5)*bit<t:
  if pos==0 and prev!=0:start=None;return
  if pos==9:
   if prev: samples.append(value);times.append(start)
   start=None;return
  if 1<=pos<=8:value|=prev<<(pos-1)
  pos+=1
with v.open('rb') as f:
 for b in f:
  digest.update(b);line=b.rstrip()
  if line.startswith(b'$var'):
   terms=line.split();names[terms[3]]=terms[4].decode();continue
  if line.startswith(b'$timescale'):assert b'1ns' in line
  if line.startswith(b'#'):current=int(line[1:]);continue
  if not line or line[:1] not in (b'0',b'1') or line[1:] not in names:continue
  pin=names[line[1:]];state=int(line[:1])
  if pins.get(pin)==state:continue
  pins[pin]=state;counts[pin]=counts.get(pin,0)+1;ends[pin]=current
  if pin!='UART_TX':continue
  advance(current)
  if not state and start is None:start=current;pos=0;value=0
  prev=state
advance(current+12*bit)
idx=samples.find(raw) if raw else -1
status=list(re.finditer(rb'(?m)^LB STATUS ms=(\d+) mode=(\w+)',raw))
first=last=None
if idx>=0 and status:
 active=out.get('scenario') in ('S2','rehearsal')
 keep=[p for p in status if not active or p[2]==b'ARMED']
 if keep:
  p,q=keep[0],keep[-1]
  first={'mcu_ms':int(p[1]),'vcd_ms':times[idx+p.start()]/1e6}
  last={'mcu_ms':int(q[1]),'vcd_ms':times[idx+q.start()]/1e6}
result=dict(elf=out.get('identity',{}).get('elf',{}).get('sha256'),scenario=out.get('scenario'),raw_sha256=hashlib.sha256(raw).hexdigest(),vcd_sha256=digest.hexdigest(),raw_bytes=len(raw),decoded_bytes=len(samples),raw_contiguous=idx>=0,first=first,last=last,independent_ms=last['vcd_ms']-first['vcd_ms'] if first and last else None,uart_status_count=len(status),transitions=counts,last_gpio_ns=ends)
result['validated_hour']=bool(out.get('scenario')=='S2' and out['valid'] and result['raw_contiguous'] and result['independent_ms'] is not None and result['independent_ms']>=3600000)
(r/'result/vcd-validation.json').write_text(json.dumps(result,indent=2))
print(r.name,result['raw_contiguous'],result['independent_ms'],result['validated_hour'])
