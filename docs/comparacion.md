| método | k | pesos | α | CPU todos los núcleos (frontera) | RAM retenida (no debe avisar) | Uso intenso normal (no debe avisar) | Degradación (debe avisar) | falsas alarmas | segundos en alerta indebida |
|---|---|---|---|---|---|---|---|---|---|
| max | — | — | 0.3 | sí (5 s) | sí ✗ (5 s) | sí ✗ (5 s) | sí ✓ (4 s) | 2 | 119 |
| weights | 3 | propuesta | 0.3 | sí (5 s) | no ✓ | no ✓ | sí ✓ (4 s) | 0 | 0 |
| weights | 5 | propuesta | 0.3 | sí (10 s) | no ✓ | no ✓ | sí ✓ (5 s) | 0 | 0 |
| weights | 10 | propuesta | 0.3 | no | no ✓ | no ✓ | sí ✓ (5 s) | 0 | 0 |
| weights | 3 | profesor (CPU 0.7, RAM 0.4) | 0.3 | sí (5 s) | sí ✗ (5 s) | sí ✗ (5 s) | sí ✓ (4 s) | 2 | 105 |
| weights | 5 | profesor (CPU 0.7, RAM 0.4) | 0.3 | sí (5 s) | sí ✗ (6 s) | sí ✗ (5 s) | sí ✓ (5 s) | 2 | 101 |
| weights | 10 | profesor (CPU 0.7, RAM 0.4) | 0.3 | sí (5 s) | sí ✗ (7 s) | sí ✗ (5 s) | sí ✓ (5 s) | 2 | 97 |
| weights | 3 | iguales (todas 1) | 0.3 | sí (5 s) | sí ✗ (6 s) | sí ✗ (5 s) | sí ✓ (4 s) | 2 | 106 |
| weights | 5 | iguales (todas 1) | 0.3 | sí (5 s) | sí ✗ (7 s) | sí ✗ (6 s) | sí ✓ (5 s) | 2 | 100 |
| weights | 10 | iguales (todas 1) | 0.3 | sí (5 s) | sí ✗ (8 s) | sí ✗ (7 s) | sí ✓ (5 s) | 2 | 92 |
| weights | 5 | propuesta | 0.1 | sí (10 s) | no ✓ | no ✓ | sí ✓ (5 s) | 0 | 10 |
| weights | 5 | propuesta | 0.6 | no | no ✓ | no ✓ | sí ✓ (5 s) | 0 | 0 |
| max | — | — | 0.1 | sí (5 s) | sí ✗ (7 s) | sí ✗ (5 s) | sí ✓ (5 s) | 2 | 169 |
| max | — | — | 0.6 | sí (5 s) | sí ✗ (5 s) | sí ✗ (5 s) | sí ✓ (4 s) | 2 | 111 |
