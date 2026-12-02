| método | k | pesos | α | CPU todos los núcleos (frontera) | RAM retenida (no debe avisar) | Uso intenso normal (no debe avisar) | Degradación (debe avisar) | falsas alarmas | segundos en alerta indebida |
|---|---|---|---|---|---|---|---|---|---|
| max | — | — | 0.3 | sí (5 s) | sí ✗ (8 s) | sí ✗ (5 s) | sí ✓ (5 s) | 2 | 133 |
| weights | 3 | propuesta | 0.3 | sí (7 s) | no ✓ | no ✓ | sí ✓ (5 s) | 1 | 8 |
| weights | 5 | propuesta | 0.3 | sí (37 s) | no ✓ | no ✓ | sí ✓ (5 s) | 1 | 7 |
| weights | 10 | propuesta | 0.3 | sí (37 s) | no ✓ | no ✓ | sí ✓ (5 s) | 0 | 0 |
| weights | 3 | profesor (CPU 0.7, RAM 0.4) | 0.3 | sí (5 s) | sí ✗ (10 s) | sí ✗ (5 s) | sí ✓ (5 s) | 2 | 65 |
| weights | 5 | profesor (CPU 0.7, RAM 0.4) | 0.3 | sí (5 s) | no ✓ | sí ✗ (5 s) | sí ✓ (5 s) | 1 | 49 |
| weights | 10 | profesor (CPU 0.7, RAM 0.4) | 0.3 | sí (5 s) | no ✓ | sí ✗ (5 s) | sí ✓ (5 s) | 1 | 47 |
| weights | 3 | iguales (todas 1) | 0.3 | sí (5 s) | sí ✗ (5 s) | sí ✗ (2 s) | sí ✓ (5 s) | 4 | 180 |
| weights | 5 | iguales (todas 1) | 0.3 | sí (5 s) | sí ✗ (5 s) | sí ✗ (4 s) | sí ✓ (5 s) | 2 | 143 |
| weights | 10 | iguales (todas 1) | 0.3 | sí (5 s) | sí ✗ (5 s) | sí ✗ (5 s) | sí ✓ (5 s) | 2 | 108 |
| weights | 5 | propuesta | 0.1 | sí (37 s) | no ✓ | no ✓ | sí ✓ (5 s) | 0 | 23 |
| weights | 5 | propuesta | 0.6 | sí (37 s) | no ✓ | no ✓ | sí ✓ (5 s) | 1 | 5 |
| max | — | — | 0.1 | sí (5 s) | sí ✗ (15 s) | sí ✗ (5 s) | sí ✓ (5 s) | 2 | 151 |
| max | — | — | 0.6 | sí (5 s) | sí ✗ (5 s) | sí ✗ (4 s) | sí ✓ (5 s) | 2 | 133 |
