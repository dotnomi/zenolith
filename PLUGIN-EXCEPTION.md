# Plugin exception

Zenolith is licensed under the GNU General Public License, version 3 or later
([LICENSE](LICENSE)). As an additional permission under section 7 of the GNU GPL version 3, the
copyright holders of Zenolith give you the following permission:

You may create, use and distribute a **Plugin** under terms of your choice, and Zenolith may load
and run it, as if the Plugin were not a work based on Zenolith.

A **Plugin** is a separately distributed shared library (or a set of them, with its data files)
that interacts with Zenolith only through the plugin interface: the functions, types and
constants declared in the header files in `sdk/include/zenolith/` of the Zenolith source code,
which are published under the MIT license.

This permission does not apply to a Plugin that contains or is derived from code of Zenolith
outside `sdk/`, or that uses functions of Zenolith not declared in those headers. Zenolith itself,
including `libzenolith-plugin`, stays under the GPL; distributing a modified Zenolith remains
subject to the GPL. If you modify Zenolith, you may extend this permission to your version, but
you are not obliged to; if you don't, delete this file from your version.
