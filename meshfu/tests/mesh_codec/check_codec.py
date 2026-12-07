"""Cross-check src/mesh/MeshProto.cpp against Google's protobuf library.

The schema below is a hand-typed subset of meshtastic/mesh.proto and
channel.proto (field numbers and types only). Frames are built and parsed
with the protobuf library and compared with what the C++ codec does.

Usage: python3 -I check_codec.py <path to codec_cli binary>
"""

import subprocess
import sys

from google.protobuf import descriptor_pb2, descriptor_pool
from google.protobuf import message_factory

F = descriptor_pb2.FieldDescriptorProto
T_FIXED32 = F.TYPE_FIXED32
T_UINT32 = F.TYPE_UINT32
T_INT32 = F.TYPE_INT32
T_BOOL = F.TYPE_BOOL
T_FLOAT = F.TYPE_FLOAT
T_STRING = F.TYPE_STRING
T_BYTES = F.TYPE_BYTES
T_MSG = F.TYPE_MESSAGE

SCHEMA = {
    "Data": [("portnum", 1, T_UINT32), ("payload", 2, T_BYTES), ("want_response", 3, T_BOOL),
             ("dest", 4, T_FIXED32), ("source", 5, T_FIXED32), ("request_id", 6, T_FIXED32),
             ("reply_id", 7, T_FIXED32), ("emoji", 8, T_FIXED32)],
    "MeshPacket": [("from", 1, T_FIXED32), ("to", 2, T_FIXED32), ("channel", 3, T_UINT32),
                   ("decoded", 4, ".t.Data"), ("encrypted", 5, T_BYTES), ("id", 6, T_FIXED32),
                   ("rx_time", 7, T_FIXED32), ("rx_snr", 8, T_FLOAT), ("hop_limit", 9, T_UINT32),
                   ("want_ack", 10, T_BOOL), ("priority", 11, T_UINT32), ("rx_rssi", 12, T_INT32),
                   ("hop_start", 15, T_UINT32), ("public_key", 16, T_BYTES)],
    "User": [("id", 1, T_STRING), ("long_name", 2, T_STRING), ("short_name", 3, T_STRING),
             ("hw_model", 5, T_UINT32), ("public_key", 8, T_BYTES)],
    "Position": [("latitude_i", 1, F.TYPE_SFIXED32), ("longitude_i", 2, F.TYPE_SFIXED32)],
    "NodeInfo": [("num", 1, T_UINT32), ("user", 2, ".t.User"), ("position", 3, ".t.Position"),
                 ("snr", 4, T_FLOAT), ("last_heard", 5, T_FIXED32), ("channel", 7, T_UINT32),
                 ("hops_away", 9, T_UINT32), ("is_favorite", 10, T_BOOL)],
    "MyNodeInfo": [("my_node_num", 1, T_UINT32), ("reboot_count", 8, T_UINT32),
                   ("min_app_version", 11, T_UINT32), ("pio_env", 13, T_STRING)],
    "ChannelSettings": [("psk", 2, T_BYTES), ("name", 3, T_STRING), ("id", 4, T_FIXED32)],
    "Channel": [("index", 1, T_INT32), ("settings", 2, ".t.ChannelSettings"), ("role", 3, T_UINT32)],
    "QueueStatus": [("res", 1, T_INT32), ("free", 2, T_UINT32), ("maxlen", 3, T_UINT32),
                    ("mesh_packet_id", 4, T_UINT32)],
    "Routing": [("error_reason", 3, T_UINT32)],
    "Heartbeat": [("nonce", 1, T_UINT32)],
    "FromRadio": [("id", 1, T_UINT32), ("packet", 2, ".t.MeshPacket"), ("my_info", 3, ".t.MyNodeInfo"),
                  ("node_info", 4, ".t.NodeInfo"), ("config_complete_id", 7, T_UINT32),
                  ("rebooted", 8, T_BOOL), ("channel", 10, ".t.Channel"),
                  ("queueStatus", 11, ".t.QueueStatus")],
    "ToRadio": [("packet", 1, ".t.MeshPacket"), ("want_config_id", 3, T_UINT32), ("disconnect", 4, T_BOOL),
                ("heartbeat", 7, ".t.Heartbeat")],
}


def build_messages():
    fdp = descriptor_pb2.FileDescriptorProto(name="t.proto", package="t", syntax="proto3")
    for name, fields in SCHEMA.items():
        m = fdp.message_type.add(name=name)
        for fname, num, ftype in fields:
            f = m.field.add(name=fname, number=num, label=F.LABEL_OPTIONAL)
            if isinstance(ftype, str):
                f.type = T_MSG
                f.type_name = ftype
            else:
                f.type = ftype
    pool = descriptor_pool.DescriptorPool()
    pool.Add(fdp)
    out = {}
    for name in SCHEMA:
        desc = pool.FindMessageTypeByName("t." + name)
        if hasattr(message_factory, "GetMessageClass"):
            out[name] = message_factory.GetMessageClass(desc)
        else:
            out[name] = message_factory.MessageFactory(pool).GetPrototype(desc)
    return out


M = build_messages()
CLI = sys.argv[1] if len(sys.argv) > 1 else "./codec_cli"
failures = []


def run(args):
    r = subprocess.run([CLI] + args, capture_output=True, text=True)
    return r.returncode, r.stdout


def decode(msg):
    rc, out = run(["decode", msg.SerializeToString().hex()])
    fields = {}
    for line in out.splitlines():
        for part in line.split(" "):
            if "=" in part:
                k, v = part.split("=", 1)
                fields.setdefault(k, v)
    # text= and names hold spaces: take them from the raw line
    for line in out.splitlines():
        if " text=[" in line:
            fields["text"] = line.split(" text=[", 1)[1].rsplit("]", 1)[0]
        if " long=[" in line:
            fields["long"] = line.split(" long=[", 1)[1].split("] short=[", 1)[0]
            fields["short"] = line.split(" short=[", 1)[1].rsplit("]", 1)[0]
        if line.startswith("node "):
            for part in line.split(" "):
                if part.startswith("snr="):
                    fields["node_snr"] = part[4:]
        if line.startswith("channel ") and " name=[" in line:
            fields["chname"] = line.split(" name=[", 1)[1].rsplit("]", 1)[0]
    return fields


def expect(label, got, want):
    if str(got) != str(want):
        failures.append(f"{label}: got {got!r} want {want!r}")
        print(f"FAIL {label}: got {got!r} want {want!r}")
    else:
        print(f"ok   {label}")


# --- decode: text packet ---
pkt = M["MeshPacket"]()
setattr(pkt, "from", 0x12345678)
pkt.to = 0xFFFFFFFF
pkt.channel = 0
pkt.id = 0xDEADBEEF
pkt.rx_time = 1765000000
pkt.rx_snr = 6.25
pkt.rx_rssi = -97
pkt.hop_limit = 2
pkt.hop_start = 3
pkt.want_ack = True
pkt.decoded.portnum = 1
pkt.decoded.payload = "Hello mesh, tab\there ✓".encode()
fr = M["FromRadio"](id=42)
fr.packet.CopyFrom(pkt)
d = decode(fr)
expect("text kind", d["kind"], "Text")
expect("text id(frame)", d["id"], 42)
expect("text from", d["from"], 0x12345678)
expect("text to", d["to"], 0xFFFFFFFF)
expect("text packet id", d.get("id"), 42)
expect("text rx", d["rx"], 1765000000)
expect("text snr", d["snr"], "6.25")
expect("text rssi", d["rssi"], -97)
expect("text hops", (d["hl"], d["hs"]), ("2", "3"))
expect("text body", d["text"], "Hello mesh, tab\there ✓")

# --- decode: routing ack ---
rt = M["Routing"](error_reason=0)
pkt2 = M["MeshPacket"]()
setattr(pkt2, "from", 0x0A0B0C0D)
pkt2.to = 0x11111111
pkt2.decoded.portnum = 5
pkt2.decoded.request_id = 0xCAFEF00D
pkt2.decoded.payload = M["Routing"](error_reason=38).SerializeToString()
fr = M["FromRadio"](id=7)
fr.packet.CopyFrom(pkt2)
d = decode(fr)
expect("routing kind", d["kind"], "Routing")
expect("routing req", d["req"], 0xCAFEF00D)
expect("routing err", d["err"], 38)

# --- decode: encrypted packet for someone else ---
pkt3 = M["MeshPacket"]()
setattr(pkt3, "from", 5)
pkt3.encrypted = b"\x01\x02\x03"
fr = M["FromRadio"](id=8)
fr.packet.CopyFrom(pkt3)
expect("encrypted kind", decode(fr)["kind"], "OtherPacket")

# --- decode: my_info ---
fr = M["FromRadio"](id=1)
fr.my_info.my_node_num = 0xA1B2C3D4
fr.my_info.reboot_count = 9
fr.my_info.pio_env = "thinknode_m4"
d = decode(fr)
expect("myinfo kind", d["kind"], "MyInfo")
expect("myinfo num", d["my"], 0xA1B2C3D4)

# --- decode: node_info with position (skipped) ---
fr = M["FromRadio"](id=2)
ni = fr.node_info
ni.num = 0x33445566
ni.user.id = "!33445566"
ni.user.long_name = "Ridge Camp Base"
ni.user.short_name = "RCB"
ni.user.public_key = b"\x00" * 32
ni.position.latitude_i = -123456789
ni.snr = -4.5
ni.last_heard = 1765001234
ni.hops_away = 0
ni.is_favorite = True
d = decode(fr)
expect("node kind", d["kind"], "NodeInfo")
expect("node num", d["num"], 0x33445566)
expect("node names", (d["long"], d["short"]), ("Ridge Camp Base", "RCB"))
expect("node snr", d["node_snr"], "-4.50")
expect("node heard", d["heard"], 1765001234)
# hops_away = 0 is the proto3 default and is not sent, so hasHops stays 0.
expect("node hops", d["hops"], "0/0")
ni.hops_away = 2
expect("node hops 2", decode(fr)["hops"], "2/1")

# --- decode: channel ---
fr = M["FromRadio"](id=3)
fr.channel.index = 1
fr.channel.role = 2
fr.channel.settings.name = "TestNet"
fr.channel.settings.psk = b"\x01"
d = decode(fr)
expect("channel kind", d["kind"], "Channel")
expect("channel fields", (d["idx"], d["role"], d["chname"]), ("1", "2", "TestNet"))

# --- decode: config complete, queue status, empty, garbage ---
expect("complete", decode(M["FromRadio"](id=4, config_complete_id=123456))["complete"], 123456)
fr = M["FromRadio"](id=5)
fr.queueStatus.free = 14
fr.queueStatus.maxlen = 16
d = decode(fr)
expect("queue", (d["kind"], d["qfree"], d["qmax"]), ("QueueStatus", "14", "16"))
rc, out = run(["decode", ""])
expect("empty", out.split()[0], "kind=Empty")
rc, out = run(["decode", "12ff01"])  # packet field claiming 255 bytes
expect("truncated", out.split()[0], "kind=Malformed")

# --- decode: reply and reaction ---
for reply, emoji in [(0xCAFEF00D, 0), (0x01020304, 1), (0, 0)]:
    pkt = M["MeshPacket"]()
    setattr(pkt, "from", 0x0A0B0C0D)
    pkt.to = 0x11223344
    pkt.id = 0x55
    pkt.decoded.portnum = 1
    pkt.decoded.payload = "\u2764".encode() if emoji else b"Sounds good"
    if reply:
        pkt.decoded.reply_id = reply
    if emoji:
        pkt.decoded.emoji = 1
    fr = M["FromRadio"](id=7)
    fr.packet.CopyFrom(pkt)
    rc, out = run(["decode", fr.SerializeToString().hex()])
    line = [l for l in out.splitlines() if l.startswith("reply ")]
    got = line[0] if line else ""
    expect(f"decode reply={reply:x} emoji={emoji}", got, f"reply id={reply} emoji={emoji}")

# --- encode: text ---
for to, ch, pid, ack, body in [(0xFFFFFFFF, 0, 0x01020304, 1, "Hi from the reader"),
                               (0x33445566, 2, 0xFFFFFFF0, 0, "x" * 233),
                               (0xFFFFFFFF, 0, 7, 1, "x" * 300)]:
    rc, out = run(["text", hex(to), str(ch), hex(pid), str(ack), body])
    tr = M["ToRadio"]()
    tr.ParseFromString(bytes.fromhex(out.strip()))
    p = tr.packet
    label = f"encode text to={to:x} len={len(body)}"
    expect(label + " to", p.to, to)
    expect(label + " ch", p.channel, ch)
    expect(label + " id", p.id, pid)
    expect(label + " ack", p.want_ack, bool(ack))
    expect(label + " port", p.decoded.portnum, 1)
    expect(label + " body", p.decoded.payload.decode(), body[:233])
    expect(label + " from unset", getattr(p, "from"), 0)

# --- encode: reply ---
for reply in [0xCAFEF00D, 1]:
    rc, out = run(["text", hex(0x33445566), "1", hex(0x99), "1", "re: yes", hex(reply)])
    tr = M["ToRadio"]()
    tr.ParseFromString(bytes.fromhex(out.strip()))
    expect(f"encode reply_id={reply:x}", tr.packet.decoded.reply_id, reply)
    expect(f"encode reply body {reply:x}", tr.packet.decoded.payload.decode(), "re: yes")
    expect(f"encode reply emoji unset {reply:x}", tr.packet.decoded.emoji, 0)
rc, out = run(["text", hex(0xFFFFFFFF), "0", hex(0x98), "1", "plain"])
tr = M["ToRadio"]()
tr.ParseFromString(bytes.fromhex(out.strip()))
expect("encode no reply_id", tr.packet.decoded.reply_id, 0)

rc, out = run(["want", "305419896"])
tr = M["ToRadio"]()
tr.ParseFromString(bytes.fromhex(out.strip()))
expect("encode want_config_id", tr.want_config_id, 305419896)
rc, out = run(["disconnect"])
tr = M["ToRadio"]()
tr.ParseFromString(bytes.fromhex(out.strip()))
expect("encode disconnect", tr.disconnect, True)

print()
print("FAILURES: %d" % len(failures))
