#!/usr/bin/env python3
"""Lista las direcciones de E/S de un proyecto OpenPLC con la StamPLC.
Lists the I/O addresses of an OpenPLC project with the StamPLC.

Lee devices/pin-mapping.json del proyecto y muestra, fila por fila, que senal es,
su direccion IEC (la del programa), su direccion Modbus (la de QModbus, un SCADA...)
y su alias. Avisa si algo no cuadra con lo que hace el firmware. Solo lee.

Reads the project's devices/pin-mapping.json and shows, row by row, the signal, its IEC
address (the program's), its Modbus address and its alias, and warns if anything does not
match the firmware. Read only.

Uso / Usage:
    python3 list_io.py ~/Proyectos/OpenPLC [--lang es|en]
Idioma por defecto / default language: STAMPLC_LANG, si no / else LANG (es* -> es, si no en).
"""
import json
import os
import sys
from pathlib import Path

TIPOS = {
    'digitalInput':  ('%IX', 'Discrete Input'),
    'digitalOutput': ('%QX', 'Coil'),
    'analogInput':   ('%IW', 'Input Register'),
    'analogOutput':  ('%QW', 'Holding Register'),
}
ORDEN_TIPOS = ['digitalInput', 'digitalOutput', 'analogInput', 'analogOutput']

# Filas basicas: el firmware escribe/lee por POSICION, en este orden. (pin, es, en)
BASICAS = {
    'digitalInput': [
        ('0', 'IN1', 'IN1'), ('1', 'IN2', 'IN2'), ('2', 'IN3', 'IN3'), ('3', 'IN4', 'IN4'),
        ('4', 'IN5', 'IN5'), ('5', 'IN6', 'IN6'), ('6', 'IN7', 'IN7'), ('7', 'IN8', 'IN8'),
        ('20', 'Botón A', 'Button A'), ('21', 'Botón B', 'Button B'), ('22', 'Botón C', 'Button C'),
        ('23', 'RTC con hora válida', 'RTC has a valid time'),
        ('24', 'Pila del RTC baja', 'RTC backup battery low'),
        ('25', 'Hora sincronizada por NTP', 'Time synced over NTP'),
    ],
    'digitalOutput': [
        ('10', 'Relé 1', 'Relay 1'), ('11', 'Relé 2', 'Relay 2'), ('12', 'Relé 3', 'Relay 3'),
        ('13', 'Relé 4', 'Relay 4'),
        ('14', 'LED rojo', 'Red LED'), ('15', 'LED verde', 'Green LED'), ('16', 'LED azul', 'Blue LED'),
        ('17', 'Apagar pantalla', 'Display off'),
    ],
    'analogInput': [
        ('30', 'Temperatura de la placa (0,1 C)', 'Board temperature (0.1 C)'),
        ('31', 'Tensión VIN (mV)', 'VIN voltage (mV)'),
        ('32', 'Corriente del conector IO (mA)', 'IO socket current (mA)'),
        ('33', 'Hora HHMM', 'Time HHMM'),
        ('34', 'Día de la semana (1 = lunes)', 'Weekday (1 = Monday)'),
        ('35', 'Señal Wi-Fi (dBm)', 'Wi-Fi signal (dBm)'),
    ],
    'analogOutput': [
        ('40', 'Ajuste del reloj, palabra alta', 'Clock setting, high word'),
        ('41', 'Ajuste del reloj, palabra baja', 'Clock setting, low word'),
        ('42', 'Página de la pantalla (0 auto, 1 placa, 2 sonda, 3 ToF, 4 ENV-III)',
         'Display page (0 auto, 1 board, 2 probe, 3 ToF, 4 ENV-III)'),
    ],
}
# La pagina de pantalla (%QW2) es opcional, pero va por posicion como las basicas
OBLIGATORIAS = {'digitalInput': 14, 'digitalOutput': 8, 'analogInput': 6, 'analogOutput': 2}

# Filas opcionales: el firmware las busca por NUMERO DE PIN
# Tipo de dato de las entradas analogicas, por pin (INT = puede ser negativo)
TIPO_AIN = {'30': 'INT', '31': 'UINT', '32': 'INT', '33': 'UINT', '34': 'UINT', '35': 'INT',
            '36': 'INT', '37': 'INT', '38': 'INT', '39': 'UINT', '43': 'UINT'}

OPCIONALES = {
    'digitalInput': {
        '26': ('Sonda DS18B20 responde', 'DS18B20 probe answers'),
        '27': ('Unit ToF con medida', 'Unit ToF has a reading'),
        '28': ('Unit ENV-III responde', 'Unit ENV-III answers'),
    },
    'analogInput': {
        '36': ('Sonda DS18B20, temperatura (0,1 C)', 'DS18B20 probe, temperature (0.1 C)'),
        '37': ('Unit ToF, distancia (mm)', 'Unit ToF, distance (mm)'),
        '38': ('Unit ENV-III, temperatura (0,1 C)', 'Unit ENV-III, temperature (0.1 C)'),
        '39': ('Unit ENV-III, humedad (0,1 %)', 'Unit ENV-III, humidity (0.1 %)'),
        '43': ('Unit ENV-III, presión (0,1 hPa)', 'Unit ENV-III, pressure (0.1 hPa)'),
    },
}

T = {
    'es': {
        'cab': ('Dirección', 'Modbus', 'Pin', 'Alias', 'Tipo', 'Señal'),
        'no_file': 'No encuentro {}',
        'no_board': 'No sé cuál es la placa del proyecto en pin-mapping.json: {}',
        'dup': 'El pin {pin} está repetido ({a} y {b}): el firmware sólo usa la primera.',
        'opt_in_basic': ('{d}: el pin {pin} es de un sensor opcional, pero está entre las filas '
                         'básicas. Falta alguna básica: el firmware no compilará.'),
        'bad_place': '  (MAL SITIO)',
        'wrong_pin': ('{d}: lleva el pin {pin}, pero el firmware escribe ahí "{que}" (pin {exp}). '
                      'Falta o sobra una fila antes.'),
        'expected': '  (esperaba pin {})',
        'unused': 'Sin uso en el firmware',
        'unused_w': '{d}: el pin {pin} no corresponde a ninguna señal.',
        'stale': ('Pin {pin}: el archivo dice {g}, pero por su posición es {d}. '
                  'Abre y guarda el proyecto en el editor.'),
        'missing': 'Faltan {n} filas de {t}: las básicas de ese tipo son obligatorias.',
        'warnings': 'AVISOS:',
        'ok': 'Sin avisos: el pin mapping cuadra con el firmware.',
    },
    'en': {
        'cab': ('Address', 'Modbus', 'Pin', 'Alias', 'Type', 'Signal'),
        'no_file': 'Cannot find {}',
        'no_board': 'Cannot tell which board of pin-mapping.json is the project\'s: {}',
        'dup': 'Pin {pin} is repeated ({a} and {b}): the firmware only uses the first one.',
        'opt_in_basic': ('{d}: pin {pin} belongs to an optional sensor but is among the basic '
                         'rows. A basic row is missing: the firmware will not compile.'),
        'bad_place': '  (WRONG PLACE)',
        'wrong_pin': ('{d}: has pin {pin}, but the firmware puts "{que}" there (pin {exp}). '
                      'A row is missing or extra before it.'),
        'expected': '  (expected pin {})',
        'unused': 'Not used by the firmware',
        'unused_w': '{d}: pin {pin} is not any signal.',
        'stale': ('Pin {pin}: the file says {g}, but by its position it is {d}. '
                  'Open and save the project in the editor.'),
        'missing': '{n} {t} rows missing: the basic rows of that type are required.',
        'warnings': 'WARNINGS:',
        'ok': 'No warnings: the pin mapping matches the firmware.',
    },
}


def idioma_por_defecto():
    v = (os.environ.get('STAMPLC_LANG') or os.environ.get('LANG') or '').lower()
    return 'es' if v.startswith('es') else 'en'


def tipo_dato(tipo, pin):
    if tipo in ('digitalInput', 'digitalOutput'):
        return 'BOOL'
    if tipo == 'analogOutput':
        return 'UINT'
    return TIPO_AIN.get(pin, '?')


def direccion(tipo, fila):
    prefijo, _ = TIPOS[tipo]
    if tipo in ('digitalInput', 'digitalOutput'):
        return f'{prefijo}{fila // 8}.{fila % 8}'
    return f'{prefijo}{fila}'


def leer_filas(proyecto, t):
    ruta = proyecto / 'devices' / 'pin-mapping.json'
    if not ruta.is_file():
        raise ValueError(t['no_file'].format(ruta))
    datos = json.loads(ruta.read_text(encoding='utf-8'))
    if isinstance(datos, list):
        return datos
    placa = None
    conf = proyecto / 'devices' / 'configuration.json'
    if conf.is_file():
        try:
            placa = json.loads(conf.read_text(encoding='utf-8')).get('deviceBoard')
        except (ValueError, AttributeError):
            placa = None
    if placa in datos:
        return datos[placa]
    candidatas = [k for k in datos if 'stamplc' in k.lower()]
    if len(candidatas) == 1:
        return datos[candidatas[0]]
    raise ValueError(t['no_board'].format(', '.join(datos)))


def informe(proyecto, lang='es'):
    """Texto completo del informe. ValueError si no se puede leer el proyecto."""
    t = T[lang]
    i = 1 if lang == 'es' else 2
    filas = leer_filas(Path(proyecto).expanduser(), t)

    avisos = []
    lineas = []
    pines_vistos = {}
    for tipo in ORDEN_TIPOS:
        del_tipo = [f for f in filas if f.get('pinType') == tipo]
        basicas = BASICAS[tipo]
        opcionales = OPCIONALES.get(tipo, {})
        nombre_modbus = TIPOS[tipo][1]
        for fila, f in enumerate(del_tipo):
            pin = str(f.get('pin', '')).strip()
            alias = f.get('alias') or ''
            dir_calc = direccion(tipo, fila)
            if pin in pines_vistos:
                avisos.append(t['dup'].format(pin=pin, a=pines_vistos[pin], b=dir_calc))
            else:
                pines_vistos[pin] = dir_calc

            if fila < len(basicas):
                pin_esperado, que = basicas[fila][0], basicas[fila][i]
                if pin in opcionales:
                    avisos.append(t['opt_in_basic'].format(d=dir_calc, pin=pin))
                    que = opcionales[pin][i - 1] + t['bad_place']
                elif pin != pin_esperado:
                    avisos.append(t['wrong_pin'].format(d=dir_calc, pin=pin, que=que, exp=pin_esperado))
                    que += t['expected'].format(pin_esperado)
            elif pin in opcionales:
                que = opcionales[pin][i - 1]
            else:
                que = t['unused']
                avisos.append(t['unused_w'].format(d=dir_calc, pin=pin))

            guardada = (f.get('address') or '').strip()
            if guardada and guardada != dir_calc:
                avisos.append(t['stale'].format(pin=pin, g=guardada, d=dir_calc))
            pin_ref = basicas[fila][0] if fila < len(basicas) else pin
            lineas.append((dir_calc, f'{nombre_modbus} {fila}', pin, alias,
                           tipo_dato(tipo, pin_ref), que))

        faltan = OBLIGATORIAS[tipo] - len(del_tipo)
        if faltan > 0:
            avisos.append(t['missing'].format(n=faltan, t=nombre_modbus))

    cab = t['cab']
    anchos = [max(len(str(x[k])) for x in lineas + [cab]) for k in range(6)]
    fmt = '  '.join('{:<' + str(a) + '}' for a in anchos)
    out = [fmt.format(*cab).rstrip(), fmt.format(*('-' * a for a in anchos)).rstrip()]
    out += [fmt.format(*linea).rstrip() for linea in lineas]
    out.append('')
    if avisos:
        out.append(t['warnings'])
        out += [' - ' + a for a in avisos]
    else:
        out.append(t['ok'])
    return '\n'.join(out) + '\n'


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
    try:
        print(informe(args[0], lang), end='')
    except ValueError as err:
        sys.exit(str(err))


if __name__ == '__main__':
    main()
