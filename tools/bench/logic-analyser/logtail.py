import socket, sys, time
s = socket.create_connection((sys.argv[1], 1514), timeout=2)
end = time.time() + float(sys.argv[2]); out = open(sys.argv[3], "ab")
while time.time() < end:
    try:
        d = s.recv(4096)
        if not d: break
        out.write(d); out.flush()
    except socket.timeout:
        pass
