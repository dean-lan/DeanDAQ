from building import *

cwd = GetCurrentDir()
src = []
path = [cwd]

if GetDepend(['PKG_USING_DDAQ']):
    # bus core (always)
    src += Glob('src/ddaq.c')
    path += [cwd + '/include']
    # msh debug commands
    if GetDepend(['DDAQ_USING_CMD']):
        src += Glob('src/ddaq_cmd.c')
    # acquisition thread template
    if GetDepend(['DDAQ_USING_ACQ']):
        src += Glob('src/ddaq_acq.c')
    # multi-source group acquisition
    if GetDepend(['DDAQ_USING_GROUP']):
        src += Glob('src/ddaq_group.c')
    # sample
    if GetDepend(['DDAQ_SAMPLE']):
        src += Glob('examples/*.c')

group = DefineGroup('DDAQ', src, depend=['PKG_USING_DDAQ'], CPPPATH=path)

Return('group')
