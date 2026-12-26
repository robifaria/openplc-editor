#!/usr/bin/env python3
"""Escribe el pin mapping completo del StamPLC en un proyecto OpenPLC.
Writes the full StamPLC pin mapping into an OpenPLC project.

Pone en devices/pin-mapping.json todas las filas que usa el firmware, en el orden que
espera (basicas y opcionales), conserva los alias que ya hubiera (por numero de pin), no
toca las filas de otras placas, pide confirmacion y luego comprueba con list_io.py.
Puts every row the firmware uses into devices/pin-mapping.json, in its order (basic and
optional), keeps existing aliases (by pin number), leaves other boards alone, asks before
writing and then checks with list_io.py.

Cierra el proyecto en el editor antes y abrelo despues.
Close the project in the editor first and open it again afterwards.

Uso / Usage:
    python3 set_pins.py ~/Proyectos/OpenPLC [--lang es|en]
(o / or set_pins_gui.py, la misma herramienta en una ventana / the same tool in a window)
Idioma por defecto / default language: STAMPLC_LANG, si no / else LANG (es* -> es, si no en).
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import list_io  # noqa: E402

PLACA = 'M5Stack StamPLC'
idioma_por_defecto = list_io.idioma_por_defecto

T = {
    'es': {
        'no_project': 'No encuentro {}: ¿es la carpeta de un proyecto OpenPLC?',
        'complete': 'El pin mapping del {p} ya está completo y en orden. No hay nada que cambiar.',
        'project': 'Proyecto: {}',
        'board1': 'AVISO: la placa del proyecto es "{b}", no "{p}".',
        'board2': '       Las filas aparecerán al elegir {p} en el editor.',
        'rows': 'Filas del {p}: ahora {a}, quedarán {n}.',
        'aliases': 'Alias conservados: {c}; alias por defecto en el resto: {r}.',
        'drop': 'Se quita la fila {t} pin {pin} ({alias}): el firmware no la usa.',
        'no_alias': 'sin alias',
        'others': 'Otras placas del archivo, sin cambios: {}',
        'close': 'Cierra el proyecto en el editor antes de seguir y ábrelo después.',
        'ask': '¿Escribir el pin mapping? (yes/no) [no]: ',
        'nothing': 'No se cambia nada.',
        'written': 'Escrito {}',
    },
    'en': {
        'no_project': 'Cannot find {}: is this an OpenPLC project folder?',
        'complete': 'The {p} pin mapping is already complete and in order. Nothing to change.',
        'project': 'Project: {}',
        'board1': 'WARNING: the project\'s board is "{b}", not "{p}".',
        'board2': '         The rows will appear when you choose {p} in the editor.',
        'rows': '{p} rows: now {a}, after {n}.',
        'aliases': 'Aliases kept: {c}; default aliases for the rest: {r}.',
        'drop': 'Removing row {t} pin {pin} ({alias}): the firmware does not use it.',
        'no_alias': 'no alias',
        'others': 'Other boards in the file, unchanged: {}',
        'close': 'Close the project in the editor before going on and open it again afterwards.',
        'ask': 'Write the pin mapping? (yes/no) [no]: ',
        'nothing': 'Nothing changed.',
        'written': 'Written {}',
    },
}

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


def cargar(proyecto, lang='es'):
    """Lee el proyecto y prepara las filas nuevas. ValueError si no es un proyecto."""
    proyecto = Path(proyecto).expanduser()
    devices = proyecto / 'devices'
    if not devices.is_dir():
        raise ValueError(T[lang]['no_project'].format(devices))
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
    return {'proyecto': proyecto, 'ruta': ruta, 'texto': texto, 'datos': datos,
            'placa_proyecto': placa_proyecto, 'antiguas': antiguas, 'nuevas': nuevas,
            'conservados': conservados, 'sobrantes': sobrantes,
            'otras': [k for k in datos if k != PLACA], 'sin_cambios': nuevas == antiguas}


def resumen(e, lang='es'):
    """Lineas que explican lo que se va a hacer."""
    t = T[lang]
    if e['sin_cambios']:
        return [t['complete'].format(p=PLACA)]
    lineas = [t['project'].format(e['proyecto'])]
    if e['placa_proyecto'] != PLACA:
        lineas.append(t['board1'].format(b=e['placa_proyecto'], p=PLACA))
        lineas.append(t['board2'].format(p=PLACA))
    lineas.append(t['rows'].format(p=PLACA, a=len(e['antiguas']), n=len(e['nuevas'])))
    lineas.append(t['aliases'].format(c=e['conservados'], r=len(e['nuevas']) - e['conservados']))
    for f in e['sobrantes']:
        lineas.append(t['drop'].format(t=f.get('pinType'), pin=f.get('pin'),
                                       alias=f.get('alias') or t['no_alias']))
    if e['otras']:
        lineas.append(t['others'].format(', '.join(e['otras'])))
    return lineas


def escribir(e):
    """Escribe el archivo con el mismo formato que el editor."""
    datos = dict(e['datos'])
    datos[PLACA] = e['nuevas']
    salida = json.dumps(datos, indent=2, ensure_ascii=False)
    if e['texto'].endswith('\n'):
        salida += '\n'
    e['ruta'].write_text(salida, encoding='utf-8')


def comprobar(proyecto, lang='es'):
    """Informe de list_io.py para el proyecto."""
    try:
        return list_io.informe(proyecto, lang)
    except ValueError as err:
        return str(err) + '\n'


def main():
    args = sys.argv[1:]
    lang = idioma_por_defecto()
    if '--lang' in args:
        k = args.index('--lang')
        if k + 1 >= len(args) or args[k + 1] not in T:
            sys.exit(__doc__)
        lang = args[k + 1]
        del args[k:k + 2]
    if len(args) != 1:
        sys.exit(__doc__)
    t = T[lang]
    try:
        e = cargar(args[0], lang)
    except ValueError as err:
        sys.exit(str(err))
    for linea in resumen(e, lang):
        print(linea)
    if e['sin_cambios']:
        return
    print(t['close'])
    if input(t['ask']).strip().lower() not in ('yes', 'y', 'si', 'sí', 's'):
        print(t['nothing'])
        return
    escribir(e)
    print(t['written'].format(e['ruta']) + '\n')
    print(comprobar(e['proyecto'], lang), end='')


if __name__ == '__main__':
    main()
