import json, contextlib, io, route4 as r
order = list(r.ORDER); best = None
for it in range(8):
    with contextlib.redirect_stdout(io.StringIO()):
        tr, vi, fail, cu = r.route(order, verbose=False)
    nets = [f.split(" to ")[0].replace("GND via for ", "GND") for f in fail]
    print(it, len(fail), fail, flush=True)
    if best is None or len(fail) < best[0]: best = (len(fail), tr, vi, list(order))
    if not fail: break
    for n in reversed(dict.fromkeys(nets)):
        if n in order: order.remove(n); order.insert(0, n)
json.dump({"tracks": best[1], "vias": best[2]}, open("routes.json", "w")); json.dump(best[3], open("order.json", "w"))
print("best", best[0], best[3][:8])
