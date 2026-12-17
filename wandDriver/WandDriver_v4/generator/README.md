Rebuild: python3 autoroute.py (only if placement changed) ; rm islands.json ; python3 gerber4.py ; python3 islands.py ; python3 gerber4.py ; python3 drc4.py ; python3 exact.py 0.18 ; python3 render4.py ; python3 order4.py ; python3 drawing4.py
Needs numpy, scipy, matplotlib, openpyxl. Parts/nets: board4.py, positions: place.py.
