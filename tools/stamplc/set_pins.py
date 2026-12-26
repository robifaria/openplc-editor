#!/usr/bin/env python3
"""Escribe el pin mapping completo del StamPLC en un proyecto OpenPLC.

Pone en devices/pin-mapping.json todas las filas que usa el firmware, en el orden que
espera: las basicas (entradas, botones, reles, LED, sensores de la placa, hora...) y las
opcionales (sonda DS18B20, Unit ToF, Unit ENV-III; sin el sensor conectado leen 0).

- Conserva tus alias: si una fila ya tenia alias, se queda (se busca por numero de pin).
  Las filas nuevas llevan un alias por defecto (IN1, RELE1, TEMP_PLACA...).
- Solo toca la parte del StamPLC: las filas de otras placas del archivo no cambian.
- Antes de escribir, ensena lo que va a hacer y pide confirmacion.
- Al terminar, comprueba el resultado con list_io.py.

Cierra el proyecto en el editor antes de ejecutarlo (si no, al guardar, el editor
escribiria encima su version) y abrelo despues.

Uso:
    python3 set_pins.py ~/Proyectos/OpenPLC
"""
import json
import subprocess
import sys
from pathlib import Path

PLACA = 'M5Stack StamPLC'

# (tipo, pin, alias por defecto), en el orden del firmware. Las basicas van por POSICION;
# las opcionales (pines 26-28, 36-39 y 43) las busca por numero, detras de las basicas.
FILAS = [
    ('digitalInput', '0', 'IN1'), ('digitalInput', '1', 'IN2'),
    ('digitalInput', '2', 'IN3'), ('digitalInput', '3', 'IN4'),
    ('digitalInput', '4', 'IN5'), ('digitalInput', '5', 'IN6'),
    ('digitalInput', '6', 'IN7'), ('digitalInput', '7', 'IN8'),
    ('digitalInput', '20', 'BTN_A'), ('digitalInput', '21', 'BTN_B'),
    ('digitalInput', '22', 'BTN_C'), ('digitalInput', '23', 'RTC_OK'),
    ('digitalInput', '24', 'RTC_PILA_BAJA'), ('digitalInput', '25', 'NTP_OK'),
    ('digitalInput', '26', 'DS_OK'), ('digitalInput', '27', 'TOF_OK'),
    ('digitalInput', '28', 'ENV_OK'),
    ('digitalOutput', '10', 'RELE1'), ('digitalOutput', '11', 'RELE2'),
    ('digitalOutput', '12', 'RELE3'), ('digitalOutput', '13', 'RELE4'),
    ('digitalOutput', '14', 'LED_ROJO'), ('digitalOutput', '15', 'LED_VERDE'),
    ('digitalOutput', '16', 'LED_AZUL'), ('digitalOutput', '17', 'PANTALLA_OFF'),
    ('analogInput', '30', 'TEMP_PLACA'), ('analogInput', '31', 'VIN_MV'),
    ('analogInput', '32', 'CORRIENTE_MA'), ('analogInput', '33', 'HORA_HHMM'),
    ('analogInput', '34', 'DIA_SEMANA'), ('analogInput', '35', 'WIFI_RSSI'),
    ('analogInput', '36', 'DS_TEMP'), ('analogInput', '37', 'TOF_MM'),
    ('analogInput', '38', 'ENV_TEMP'), ('analogInput', '39', 'ENV_HUM'),
    ('analogInput', '43', 'ENV_PRES'),
    ('analogOutput', '40', 'RTC_SET_H'), ('analogOutput', '41', 'RTC_SET_L'),
    ('analogOutput', '42', 'PANTALLA_PAGINA'),
]
PREFIJO = {'digitalInput': '%IX', 'digitalOutput': '%QX', 'analogInput': '%IW', 'analogOutput': '%QW'}


def direccion(tipo, fila):
    if tipo in ('digitalInput', 'digitalOutput'):
        return f'{PREFIJO[tipo]}{fila // 8}.{fila % 8}'
    return f'{PREFIJO[tipo]}{fila}'


def construir(antiguas):
    alias_viejo = {}
    for f in antiguas:
        clave = (f.get('pinType'), str(f.get('pin', '')).strip())
        if f.get('alias') and clave not in alias_viejo:
            alias_viejo[clave] = f['alias']
    nuevas, cuenta, conservados = [], {}, 0
    for tipo, pin, alias in FILAS:
        n = cuenta.get(tipo, 0)
        cuenta[tipo] = n + 1
        if (tipo, pin) in alias_viejo:
            alias = alias_viejo[(tipo, pin)]
            conservados += 1
        nuevas.append({'pin': pin, 'pinType': tipo, 'address': direccion(tipo, n), 'alias': alias})
    conocidas = {(t, p) for t, p, _ in FILAS}
    sobrantes = [f for f in antiguas
                 if (f.get('pinType'), str(f.get('pin', '')).strip()) not in conocidas]
    return nuevas, conservados, sobrantes


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    proyecto = Path(sys.argv[1]).expanduser()
    devices = proyecto / 'devices'
    if not devices.is_dir():
        sys.exit(f'No encuentro {devices}: ¿es la carpeta de un proyecto OpenPLC?')
    ruta = devices / 'pin-mapping.json'

    placa_proyecto = None
    conf = devices / 'configuration.json'
    if conf.is_file():
        try:
            placa_proyecto = json.loads(conf.read_text(encoding='utf-8')).get('deviceBoard')
        except (ValueError, AttributeError):
            placa_proyecto = None

    texto = ruta.read_text(encoding='utf-8') if ruta.is_file() else ''
    datos = json.loads(texto) if texto.strip() else {}
    if isinstance(datos, list):  # formato antiguo: una sola lista, de la placa del proyecto
        datos = {placa_proyecto or PLACA: datos}
    antiguas = datos.get(PLACA, [])

    nuevas, conservados, sobrantes = construir(antiguas)
    if nuevas == antiguas:
        print(f'El pin mapping del {PLACA} ya está completo y en orden. No se cambia nada.')
        return

    print(f'Proyecto: {proyecto}')
    if placa_proyecto != PLACA:
        print(f'AVISO: la placa del proyecto es "{placa_proyecto}", no "{PLACA}".')
    print(f'Filas del {PLACA}: ahora {len(antiguas)}, quedarán {len(nuevas)}.')
    print(f'Alias conservados: {conservados}; alias por defecto en el resto: {len(nuevas) - conservados}.')
    for f in sobrantes:
        print(f'Se quita la fila {f.get("pinType")} pin {f.get("pin")} '
              f'({f.get("alias") or "sin alias"}): el firmware no la usa.')
    otras = [k for k in datos if k != PLACA]
    if otras:
        print('Otras placas del archivo, sin cambios: ' + ', '.join(otras))
    print('Cierra el proyecto en el editor antes de seguir y ábrelo después.')
    if input('¿Escribir el pin mapping? (yes/no) [no]: ').strip().lower() not in ('yes', 'y', 'si', 'sí', 's'):
        print('No se cambia nada.')
        return

    datos[PLACA] = nuevas
    salida = json.dumps(datos, indent=2, ensure_ascii=False)
    if texto.endswith('\n'):
        salida += '\n'
    ruta.write_text(salida, encoding='utf-8')
    print(f'Escrito {ruta}\n')

    list_io = Path(__file__).with_name('list_io.py')
    if list_io.is_file():
        subprocess.run([sys.executable, str(list_io), str(proyecto)])


if __name__ == '__main__':
    main()
