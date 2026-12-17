// Mock physical measurements only. Each module holds its own state and NAND pages.
const fs = require("node:fs")
const assert = require("node:assert/strict")
const boards = {}
let log = "", wire = [], breakWord = -1, dropAck = false
for (const id of [2, 3]) {
  const module = new WebAssembly.Module(fs.readFileSync("V"+id+".wasm"))
  const env = {
    send_words(ptr, n) {
      const other = boards[5-id]
      const words = new Uint16Array(boards[id].memory.buffer, ptr, n)
      const rx = new Uint16Array(other.memory.buffer, other.rx_addr(), n)
      rx.set(words)
      if (id === 2 && dropAck && rx[1] === 0x183) return
      if (id === 2 && breakWord >= 0) {rx[breakWord] ^= 0x80; breakWord = -1}
      other.rx_done(n)
      if (id === 3) other.DualPoll()
    },
    uart_words(ptr, n) {
      const buf = Buffer.from(new Uint8Array(boards[id].memory.buffer, ptr, n*2))
      wire.push(buf.swap16())
    },
    text_msg(ptr) {
      const view = Buffer.from(boards[id].memory.buffer)
      log += view.toString("ascii",ptr,view.indexOf(0,ptr))
    }
  }
  boards[id] = new WebAssembly.Instance(module,{env}).exports
}
const s = boards[2], m = boards[3]
for(const board of [m,s]){
  const got=[0,1,2,3,4,5,6,7].map(i=>board.burstTest(i))
  assert.deepEqual(got,[0,7,8,7,6,5,8,7])
}
console.log("PASS  both ReadBurst loops, 1001 frames, first discard, exact word order, counter wrap, gap, SPI fault, sync glitch, missed edge, first timeout")
function init(){
  m.boot(1);s.boot(1);log="";wire=[];dropAck=false
}
init()
m.legacy()
assert.equal(m.monitor(0),2)
m.acquire(1)
assert.equal(m.monitor(7),1)
assert.equal(s.monitor(7),1)
assert.equal(m.monitor(2),0)
m.acquire(1)
assert.match(log,/SAVED=00000002\r\nACK STOP DONE/)
for(const b of [m,s]) {
  assert.equal(b.monitor(2),2)
  assert.equal(b.monitor(4),0)
  assert.equal(b.monitor(7),0)
}
assert.equal(s.monitor(5),3)
assert.equal(m.monitor(5),6)
assert.equal(m.monitor(9),s.monitor(9))
log=""
m.DualStatus()
assert.match(log,/LINK=00000000 .*SAVED=00000002 ERR=00000000/)
assert.match(log,/SYNC RUN2=\w{8} SAVED2=00000002 E3=000003E9 E2=000003E9 F3=00041003 F2=00041002 SP3=001F3800 SP2=001F3800/)
s.boot(0);m.boot(0)
assert.equal(m.monitor(0),4)
assert.equal(s.monitor(0),2)
log=""
m.download(2)
assert.equal(log,"DUAL SENT=00000002 SKIPPED=00000000\r\nACK PLAY DONE\r\n")
assert.equal(wire.length,126)
fs.writeFileSync("paired_fixture.bin", Buffer.concat([...wire,Buffer.from(log)]))
wire=[];log=""
for(let i=0;i<4;i++)m.acquire(4)
assert.equal(m.monitor(2),4)
m.download(2)
assert.equal(wire.length,4*63)
wire=[]
m.download(1)
assert.equal(wire.length,6*63)
assert.match(log,/SENT=00000006 SKIPPED=00000002/)
wire=[];log=""
m.spoil(7,1)
m.download(2)
assert.match(log,/ERR DPLY CODE=0000000E/)
assert.equal(wire.length,0)
console.log("PASS  different initial indices, A/B stop, three writes, reboot scan, newest/all, bad latest association")
init();m.acquire(2);m.acquire(2)
s.spoil(0,2);m.download(2)
assert.match(log,/ERR DPLY CODE=00000010/)
assert.equal(wire.length,0)
init();m.acquire(2);m.acquire(2)
s.spoil(0,3);m.download(2)
assert.match(log,/ERR DPLY CODE=0000000F/)
assert.equal(wire.length,0)
console.log("PASS  reject corrupt wave and wrong reverse reference even if association CRC is valid")
init();s.fault(7,0);m.acquire(2)
assert.equal(m.monitor(3),7)
assert.equal(m.monitor(10),7)
assert.equal(m.monitor(5),0)
init();m.fault(5,0);m.acquire(2)
assert.equal(m.monitor(3),5)
assert.equal(s.monitor(4),0)
assert.equal(s.monitor(5),0)
init();breakWord=2;m.acquire(2)
assert.equal(m.monitor(3),9)
assert.equal(m.monitor(5),0)
console.log("PASS  missing frame on V2, first edge timeout on V3, bad U31 reply CRC")
init();m.acquire(2);s.fault(0,3);m.acquire(2)
assert.equal(m.monitor(3),13)
assert.equal(s.monitor(8),4)
assert.equal(m.monitor(2),0)
assert.equal(m.monitor(7),0)
m.boot(0);s.boot(0)
assert.equal(s.monitor(6),0)
assert.equal(m.monitor(6),0)
assert.equal(s.monitor(0),2)
assert.equal(m.monitor(0),2)
init();m.acquire(2);dropAck=true;m.acquire(2)
assert.equal(m.monitor(3),9)
assert.equal(m.monitor(2),0)
assert.equal(s.monitor(2),2)
m.boot(0);s.boot(0)
assert.equal(s.monitor(6),2)
assert.equal(m.monitor(6),0)
dropAck=false;m.acquire(2);m.acquire(2);wire=[];m.download(2)
assert.equal(wire.length,126)
init();m.acquire(2);s.expire()
assert.equal(s.monitor(3),19)
assert.equal(s.monitor(7),0)
console.log("PASS  NAND failure, incomplete reboot, lost STORE acknowledgement, fresh run recovery, expiry")
