#!/usr/bin/env python3
"""Lista las direcciones de E/S de un proyecto OpenPLC con la StamPLC.

Lee devices/pin-mapping.json del proyecto y muestra, fila por fila, que senal es,
su direccion IEC (la del programa), su direccion Modbus (la de QModbus, un SCADA...)
y su alias. Avisa si algo no cuadra con lo que hace el firmware.

Solo lee: no cambia nada.

Uso:
    python3 list_io.py ~/Proyectos/OpenPLC
"""
import json
import sys
from pathlib import Path

TIPOS = {
    'digitalInput':  ('%IX', 'Discrete Input'),
    'digitalOutput': ('%QX', 'Coil'),
    'analogInput':   ('%IW', 'Input Register'),
    'analogOutput':  ('%QW', 'Holding Register'),
}
ORDEN_TIPOS = ['digitalInput', 'digitalOutput', 'analogInput', 'analogOutput']

# Filas basicas: el firmware escribe/lee por POSICION, en este orden
BASICAS = {
    'digitalInput': [
        ('0', 'IN1'), ('1', 'IN2'), ('2', 'IN3'), ('3', 'IN4'),
        ('4', 'IN5'), ('5', 'IN6'), ('6', 'IN7'), ('7', 'IN8'),
        ('20', 'Botón A'), ('21', 'Botón B'), ('22', 'Botón C'),
        ('23', 'RTC con hora válida'), ('24', 'Pila del RTC baja'),
        ('25', 'Hora sincronizada por NTP'),
    ],
    'digitalOutput': [
        ('10', 'Relé 1'), ('11', 'Relé 2'), ('12', 'Relé 3'), ('13', 'Relé 4'),
        ('14', 'LED rojo'), ('15', 'LED verde'), ('16', 'LED azul'),
        ('17', 'Apagar pantalla'),
    ],
    'analogInput': [
        ('30', 'Temperatura de la placa (0,1 C)'), ('31', 'Tensión VIN (mV)'),
        ('32', 'Corriente del conector IO (mA)'), ('33', 'Hora HHMM'),
        ('34', 'Día de la semana (1 = lunes)'), ('35', 'Señal Wi-Fi (dBm)'),
    ],
    'analogOutput': [
        ('40', 'Ajuste del reloj, palabra alta'), ('41', 'Ajuste del reloj, palabra baja'),
        ('42', 'Página de la pantalla (0 auto, 1 placa, 2 sonda, 3 ToF, 4 ENV-III)'),
    ],
}
# La pagina de pantalla (%QW2) es opcional, pero va por posicion como las basicas
OBLIGATORIAS = {'digitalInput': 14, 'digitalOutput': 8, 'analogInput': 6, 'analogOutput': 2}

# Filas opcionales: el firmware las busca por NUMERO DE PIN
# Tipo de dato de las entradas analogicas, por pin (INT = puede ser negativo)
TIPO_AIN = {'30': 'INT', '31': 'UINT', '32': 'INT', '33': 'UINT', '34': 'UINT', '35': 'INT',
            '36': 'INT', '37': 'INT', '38': 'INT', '39': 'UINT', '43': 'UINT'}


def tipo_dato(tipo, pin):
    if tipo in ('digitalInput', 'digitalOutput'):
        return 'BOOL'
    if tipo == 'analogOutput':
        return 'UINT'
    return TIPO_AIN.get(pin, '?')


OPCIONALES = {
    'digitalInput': {
        '26': 'Sonda DS18B20 responde',
        '27': 'Unit ToF con medida',
        '28': 'Unit ENV-III responde',
    },
    'analogInput': {
        '36': 'Sonda DS18B20, temperatura (0,1 C)',
        '37': 'Unit ToF, distancia (mm)',
        '38': 'Unit ENV-III, temperatura (0,1 C)',
        '39': 'Unit ENV-III, humedad (0,1 %)',
        '43': 'Unit ENV-III, presión (0,1 hPa)',
    },
}


def direccion(tipo, fila):
    prefijo, _ = TIPOS[tipo]
    if tipo in ('digitalInput', 'digitalOutput'):
        return f'{prefijo}{fila // 8}.{fila % 8}'
    return f'{prefijo}{fila}'


def leer_filas(proyecto):
    ruta = proyecto / 'devices' / 'pin-mapping.json'
    if not ruta.is_file():
        sys.exit(f'No encuentro {ruta}')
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
    sys.exit('No sé cuál es la placa del proyecto en pin-mapping.json: ' + ', '.join(datos))


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    proyecto = Path(sys.argv[1]).expanduser()
    filas = leer_filas(proyecto)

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
                avisos.append(f'El pin {pin} está repetido ({pines_vistos[pin]} y {dir_calc}): '
                              'el firmware sólo usa la primera.')
            else:
                pines_vistos[pin] = dir_calc

            if fila < len(basicas):
                pin_esperado, que = basicas[fila]
                if pin in opcionales:
                    avisos.append(f'{dir_calc}: el pin {pin} es de un sensor opcional, pero está '
                                  'entre las filas básicas. Falta alguna básica: el firmware no '
                                  'compilará.')
                    que = opcionales[pin] + '  (MAL SITIO)'
                elif pin != pin_esperado:
                    avisos.append(f'{dir_calc}: lleva el pin {pin}, pero el firmware escribe ahí '
                                  f'"{que}" (pin {pin_esperado}). Falta o sobra una fila antes.')
                    que += f'  (esperaba pin {pin_esperado})'
            elif pin in opcionales:
                que = opcionales[pin]
            else:
                que = 'Sin uso en el firmware'
                avisos.append(f'{dir_calc}: el pin {pin} no corresponde a ninguna señal.')

            guardada = (f.get('address') or '').strip()
            if guardada and guardada != dir_calc:
                avisos.append(f'Pin {pin}: el archivo dice {guardada}, pero por su posición es '
                              f'{dir_calc}. Abre y guarda el proyecto en el editor.')
            pin_ref = basicas[fila][0] if fila < len(basicas) else pin
            lineas.append((dir_calc, f'{nombre_modbus} {fila}', pin, alias,
                           tipo_dato(tipo, pin_ref), que))

        faltan = OBLIGATORIAS[tipo] - len(del_tipo)
        if faltan > 0:
            avisos.append(f'Faltan {faltan} filas de {nombre_modbus}: las básicas de ese tipo '
                          'son obligatorias.')

    cab = ('Dirección', 'Modbus', 'Pin', 'Alias', 'Tipo', 'Señal')
    anchos = [max(len(str(x[i])) for x in lineas + [cab]) for i in range(6)]
    fmt = '  '.join('{:<' + str(a) + '}' for a in anchos)
    print(fmt.format(*cab).rstrip())
    print(fmt.format(*('-' * a for a in anchos)).rstrip())
    for linea in lineas:
        print(fmt.format(*linea).rstrip())

    print()
    if avisos:
        print('AVISOS:')
        for a in avisos:
            print(' - ' + a)
    else:
        print('Sin avisos: el pin mapping cuadra con el firmware.')


if __name__ == '__main__':
    main()
