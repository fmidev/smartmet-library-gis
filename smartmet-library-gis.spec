%bcond_with tests
%define DIRNAME gis
%define LIBNAME smartmet-%{DIRNAME}
%define SPECNAME smartmet-library-%{DIRNAME}
Summary: gis library
Name: %{SPECNAME}
Version: 27.1.2
Release: 1%{?dist}.fmi
License: MIT
Group: Development/Libraries
URL: https://github.com/fmidev/smartmet-library-gis
Source0: %{name}.tar.gz
BuildRoot: %{_tmppath}/%{name}-%{version}-%{release}-buildroot-%(%{__id_u} -n)

BuildRequires: proj97-devel

# https://fedoraproject.org/wiki/Changes/Broken_RPATH_will_fail_rpmbuild
%global __brp_check_rpaths %{nil}

%if 0%{?rhel} && 0%{rhel} < 9
%define smartmet_boost boost169
%define smartmet_sfcgal smartmet-SFCGAL
%else
%define smartmet_boost boost
%define smartmet_sfcgal SFCGAL
%endif

%define smartmet_fmt_min 12.0.0
%define smartmet_fmt_max 13.0.0
%define smartmet_fmt fmt-libs >= %{smartmet_fmt_min}, fmt-libs < %{smartmet_fmt_max}
%define smartmet_fmt_devel fmt-devel >= %{smartmet_fmt_min}, fmt-devel < %{smartmet_fmt_max}

BuildRequires: %{smartmet_boost}-devel
BuildRequires: %{smartmet_fmt_devel}
BuildRequires: gcc-c++
BuildRequires: proj97-devel
BuildRequires: gdal312-devel
BuildRequires: geos313-devel
BuildRequires: libtiff-devel >= 4.1
BuildRequires: make
BuildRequires: rpm-build
BuildRequires: double-conversion-devel
BuildRequires: libcurl-devel >= 7.61.0
BuildRequires: smartmet-library-macgyver-devel >= 26.12.3
BuildRequires: %{smartmet_sfcgal} >= 1.3.1
%if %{with tests}
BuildRequires: smartmet-library-regression
BuildRequires: smartmet-test-data
%endif
BuildRequires: sqlite-devel
BuildRequires: libcurl-devel
Obsoletes: libsmartmet-gis < 16.12.20
Obsoletes: libsmartmet-gis-debuginfo < 16.12.20
Provides: %{LIBNAME}
Requires: %{smartmet_boost}-thread
Requires: %{smartmet_fmt}
Requires: double-conversion
Requires: gdal312-libs
Requires: geos313
Requires: proj97
Requires: libtiff >= 4.1
Requires: libcurl >= 7.61.0
Requires: smartmet-library-macgyver >= 26.12.3
#TestRequires: %{smartmet_boost}-devel
#TestRequires: %{smartmet_fmt_devel}
#TestRequires: gcc-c++
#TestRequires: gdal312-devel
#TestRequires: geos313-devel
#TestRequires: smartmet-timezones >= 26.9.26
#TestRequires: make
#TestRequires: smartmet-library-macgyver-devel >= 26.12.3
#TestRequires: smartmet-library-macgyver >= 26.12.3
#TestRequires: smartmet-library-regression
#TestRequires: smartmet-test-data
#TestRequires: gtest-devel

%description
FMI GIS library

%prep
rm -rf $RPM_BUILD_ROOT

%setup -q -n %{SPECNAME}

%build
make %{_smp_mflags}
%if %{with tests}
make test %{_smp_mflags} CI=Y
%endif

%install
%makeinstall

%clean
rm -rf $RPM_BUILD_ROOT

%files
%defattr(0775,root,root,0775)
%{_libdir}/libsmartmet-%{DIRNAME}.so

# Development files

%package -n %{SPECNAME}-devel
Summary: FMI GIS library development files
Provides: %{SPECNAME}-devel
Requires: %{SPECNAME} = %{version}-%{release}
Requires: geos313-devel
Requires: %{smartmet_boost}-devel
Requires: fmt-devel >= 7.1.3
Requires: gcc-c++
Requires: gdal312-devel
Requires: proj97-devel
Requires: libtiff-devel >= 4.1
Requires: smartmet-library-macgyver-devel >= 26.12.3
Obsoletes: libsmartmet-gis-devel < 16.2.20

%description -n %{SPECNAME}-devel
FMI GIS library development files

%files -n %{SPECNAME}-devel
%defattr(0664,root,root,0775)
%{_includedir}/smartmet/%{DIRNAME}

# Static library for development

%package -n %{SPECNAME}-static
Summary: FMI GIS library static library
Provides: %{SPECNAME}-static
Requires: %{SPECNAME} = %{version}-%{release}
Requires: %{SPECNAME}-devel = %{version}-%{release}

%description -n %{SPECNAME}-static
FMI GIS library static library

%files -n %{SPECNAME}-static
%defattr(0664,root,root,0775)
%{_libdir}/libsmartmet-%{DIRNAME}.a

%changelog
* Sat Jan  2 2027 Mika Heiskanen <mika.heiskanen@fmi.fi> - 27.1.2-1.fmi
- Replaced the sqlite3pp library with direct SQLite calls when reading the PROJ database

* Sat Dec 26 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.26-2.fmi
- UTM projections are clipped to the hemisphere about the central meridian of the zone, polygons on the far side of the globe projected to garbage
- The interrupts of the target projection are built once per CoordinateTransformation instead of once per geometry
- Features inside the clip area of the projection are not overlaid with it, which is faster and keeps invalid polygons
- Spatial references are created from definitions only, not from files or URLs
- Fixed OGC:CRS84 and other definitions whose authority is not EPSG

* Wed Dec 23 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.23-1.fmi
- lineclip and polyclip with a Box skip a polygon whose exterior is wholly beyond one side of the box after one pass over the exterior, without copying or analysing its rings: clipping the polygons of a map to a tile is about five times faster as polygons and up to twice as fast as lines. The results do not change

* Mon Dec 21 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.21-4.fmi
- CoordinateMatrix constructor for coordinates made by the caller, with a hash identifying them

* Mon Dec 21 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.21-3.fmi
- GeometryAmalgamator length and area limits may be given in metres or degrees (Unit::Metre, Unit::Degree) and are then converted to the units of the coordinate system of the geometries; by default they stay in coordinate units. ABI change: the class has new members, smartmet-engine-gis and smartmet-plugin-wms must be rebuilt
* Mon Dec 21 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.21-2.fmi
- Added Fmi::gdalRegisterAll(), which registers the GDAL drivers once per process: concurrent GDALAllRegister() calls corrupt the heap, even after the first call has finished

* Mon Dec 21 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.21-1.fmi
- Refuse polygon amalgamation when the length limit is so small that the densified triangulation would need over 10 million vertices: amalgamation_length=0.03 meant as degrees but applied to a European country table in EPSG:3067 metres asked for billions of vertices and exhausted 64 GB of memory
* Fri Dec 18 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.18-1.fmi
- Fixed the analysis of grid cells for contouring to accept the triangles next to a pole, which is a point in polar maps, and the thin cells near it: global data had a hole of the size of a grid cell at the pole, with notches along the axes of the map. A thin cell is now rejected only if it is much longer than the cells beside it, as at a projection discontinuity
- CoordinateMatrix::set() now makes the hash value of the matrix Fmi::bad_hash: the hash value tells how the matrix was constructed and projected, not what was set, and matrices of the same size filled point by point had the same hash value. Users of the hash value must not cache matrices with a bad hash value
- Fixed the analysis of grid cells to find where global grids of less than about 100 columns jump from one edge of the map to the other: the jump had to be 100 times longer than the other steps, now 10 times. World maps of such grids whose edges cut the grid had a strip without data at one or both edges

* Thu Dec 17 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.17-1.fmi
- Fixed the projected bounds of EPSG coordinate systems to cover the whole area of use instead of the box spanned by two of its corners: the bounds of polar systems such as EPSG:3413 were not even boxes

* Sat Dec 12 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.12-1.fmi
- Geometry expansion requires a finite radius not larger than the circumference of the Earth
- Very small expansion radii no longer produce an invalid geometry

* Fri Dec 11 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.11-1.fmi
- Fixed a spatial reference leak when reading PostGIS layers without a spatial reference
- WKT curved geometries are converted to linear ones

* Tue Dec  8 2026 Andris Pavēnis <andris.pavenis@fmi.fi> 26.12.8-1.fmi
- Repackage

* Sun Dec 6 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.6-1.fmi
- Map geometries are projected about 40 % faster: the vertices of a line are projected in one call, and features far from a projection cut skip the cut overlay

* Thu Dec 3 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.3-2.fmi
- Polygon clipping rewritten: RectPolygonClipper and CirclePolygonClipper reconnect clipped polygons, fixing many box, rectangle, circle and sphere clipping and cutting cases (touching boundaries, corners, holes, long arcs, maximum segment length); RectClipper renamed to ClipBuilder (ABI change)
- Fmi::Attribute has a 64-bit integer alternative for PostGIS integer attributes (ABI change)
- Fixed the projection center of Shape_sphere, the projection info of +init=epsg:NNNN references, GSHHS polygons spanning all longitudes, simplifier and smoother geometry types
- PointGridding extends its coarse grid over the edge strip and uses stations where the background is missing

* Thu Dec 3 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.3-1.fmi
- Repackaged due to the ABI change of the date library in macgyver

* Wed Dec  2 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.12.2-1.fmi
- Fixed OGR::constructGeometry returning empty geometries and despeckle crashing on empty
  polygons
- Fixed PostGIS::read failing on NULL attribute values, and a where clause leaking into
  later reads on the same connection
- Fixed CoordinateMatrix::swap, GeometrySmoother throwing for points, and
  GeometryAmalgamator losing the spatial reference of merged polygons
- SRTM tile names outside the globe are rejected

* Mon Nov 30 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.30-3.fmi
- Clipping and cutting with a circle or a sphere find the next line along the edge from sorted
  angles instead of studying all the remaining lines. A polygon crossing a sphere thousands of
  times is clipped a hundred times faster. The results do not change
- GDAL error messages are now included in the exceptions thrown when a GDAL call fails, for example when no geometry can be reprojected

* Mon Nov 30 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.30-2.fmi
- Clipping and cutting with shapes (rectangle, circle, sphere) no longer compares all vertices
  of each resulting ring with each other: a polygon of 100 000 vertices took a second
- Clipping and cutting with shapes reconnect the lines and assign the holes without comparing
  everything with everything, a rectangle also finds the next line along its edges directly
- Fixed reading past the end of a line split at more than one point where the parts of a
  polygon touch each other, which could crash
- Fixed a double delete of the holes of a polygon cut into several parts by a shape

* Mon Nov 30 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.30-1.fmi
- Rectangle clipping and cutting are much faster for polygons which cross the box hundreds of
  times or have a large number of holes: the lines are reconnected and the holes assigned
  without comparing everything with everything. The results do not change
- Rectangle clipping and cutting: a segment entering the box from a corner region now enters
  through the edge it crosses last, decided with double-double precision. The rounded crossing
  with the other edge could fall exactly on the corner, up to 1e-4 from the true entry point
  for a segment nearly parallel to an edge
- Line clipping keeps a line which goes into the box and straight back out. The spike removal
  of the 2021 fix and the collapsed sliver removal of 26.11.13-3 now apply only to polygons
- Randomized tests now cover five boxes (unit, web mercator tiles at zoom 10 and 0, degrees and
  a tiny box), corner regions, the symmetric difference with the exact result, and lineclip
  and linecut of lines and polygon boundaries

* Fri Nov 27 2026 Andris Pavēnis <andris.pavenis@fmi.fi> 26.11.27-1.fmi
- Add cancelation check in possibly long operations

* Fri Nov 13 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.13-3.fmi
- Rectangle cutting: a hole touching the box at a single point is now merged with the hole cut
  by the box, previously the box was not cut out at all. Collapsed slivers without area are
  discarded
- Added randomized polyclip and polycut tests with slivers crossing the box edges, the same
  test as in GEOS for RectangleIntersection

* Fri Nov 13 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.13-2.fmi
- Rectangle clipping and cutting: intersections with the box edges are calculated with
  double-double precision from the original segment end points, so that rounding can no longer
  swap the order of nearly coincident exit and entry points along an edge. Previously a sliver
  just outside the box could cause the polygon to be wrapped around the entire box
- Rectangle clipping: a hole touching the box at a single point no longer replaces the result,
  and a polygon touching the box at a single point is no longer wrapped around the box
- Rectangle cutting: collapsed slivers with less than 4 points are discarded
- Added OGR::isClockwise, a robust signed area based orientation test. OGRLinearRing::isClockwise fails for needle-like spikes at the lowest vertex, which caused wrong winding normalization

* Fri Nov 13 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.13-1.fmi
- Include cleanup: headers include what they use and prefer forward declarations,
  unnecessary includes removed. No functional changes, but code using these headers may
  need to add includes it used to get indirectly

* Thu Nov 12 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.12-1.fmi
- GeometryProjector: fixed the regressions of 26.11.11 (inverted polygons and extra edges along the box borders in for example polar stereographic maps). Whether the box is inside a polygon ring is now tested in source coordinates, since a projected ring may enclose a point at infinity. Projected vertices are rejected again if they are farther than 10 box sizes or 4 densification steps from the box, the larger of the two

* Wed Nov 11 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.11-1.fmi
- GeometryProjector: a polygon covering the whole projected box without any edges inside it is no longer projected to an empty geometry, the box is filled (or emptied if inside a hole). Also projected vertices are no longer rejected as implausible if they are within half the circumference of the Earth from the box, which made polygons disappear or lose edges in zoomed in map tiles

* Sun Nov  1 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.11.1-1.fmi
- Point gridding: terrain covariates (Terrain::addCovariate, Options::covariates) as additional trend predictors, such as the fraction of sea smoothed over 10 km, which reduces the cross-validation RMSE by 1.3-3.1 % overall and 5-9 % on the coast. The covariates are limited to a smooth bound of their range at nearby stations, so that a coastal sea effect is not extrapolated to the open sea. ABI change: PointGridding::Options and Terrain layout

* Fri Oct 30 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.30-1.fmi
- Point gridding: optimal interpolation of the residuals (Options::residuals, oiScales, oiSigmaH, oiErrorRatio) is the new default, slightly more accurate than the Barnes passes in cross-validation at about the same cost. ABI change: PointGridding::Options layout

* Mon Oct 26 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.26-2.fmi
- Point gridding: the trend fit and the analysis setup split into smaller functions

* Mon Oct 26 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.26-1.fmi
- PointGridding: optional lower and upper limits of the values (Options::lowerLimit, upperLimit), applied after the trend and every residual pass and in the gross error check, so that stations at a limit neither spread spurious residuals nor get rejected for disagreeing with a trend beyond the limit. ABI change: the layout of PointGridding::Options changed

* Sat Oct 24 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.24-1.fmi
- PointGridding can correct a background such as a forecast with the observations

* Tue Oct 21 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.21-1.fmi
- Added Fmi::PointGridding for fast terrain-aware gridding of point observations
* Mon Oct 19 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.17-2.fmi
- Repackaged: simultaneous CI runs corrupted the 26.10.17-1 RPMs
* Sat Oct 17 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.17-1.fmi
- Wrap lines longer than 100 columns in the refactored code
- Shape_rect: restore the case comments of the inside and edge sections lost in the clip and cut
  refactoring
- Split functions with a cognitive complexity above 25 into smaller helpers, no functional changes
- ABI change: new or changed members in installed headers, dependent packages must be rebuilt

* Fri Oct 16 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.16-1.fmi
- Fixed compiler warnings and clang-tidy findings (unused code, unreachable code, empty statements, member initialization, parameter passing, noexcept), no functional changes

* Thu Oct 15 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.15-1.fmi
- Declare member functions and parameters const where nothing is modified (const correctness), no functional changes
- Removed the redundant non-const OGRSpatialReference constructor of the private SpatialReference::Impl
- Fixed mechanical clang-tidy findings (internal linkage, unused parameters, initialization, redundant code), no functional changes
- Fixed clang-tidy style findings (loops, nested conditionals, dead code)
- Fixed clang-tidy correctness findings (member initialization, rule of five, printf formats, dead stores)

* Sun Oct 11 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.11-1.fmi
- Use auto and return {} where clang-tidy suggests it, no functional changes
- Use emplace and C++ standard library headers where clang-tidy suggests it, no functional changes

* Sun Oct 04 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.4-1.fmi
- OGRSpatialReferenceFactory::Create() hands every caller its own spatial reference instead of a pointer to one process-wide cached object. Concurrent modification of a shared spatial reference corrupted the heap, and the API invited it by returning a mutable pointer. SpatialReferenceOwnershipTest reproduces the old failure.
- Clones come from a per-thread sample cloned once from a master object, so the steady-state path takes no lock. SetSampleStoreSize() bounds the per-thread sample count (default 64).
- Merged the factory's parsed-object cache and SpatialReference's derived-value cache into one store, CrsRegistry, with the derived values computed lazily
- OGRCoordinateTransformationFactory::Create() no longer locks around OGRCreateCoordinateTransformation(), since both spatial references are private clones
- ABI is additive: SpatialReference's declarations are unchanged and the factory header only gained functions

* Sat Oct 03 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.3-1.fmi
- Use the newbase FMI sphere radius for the FMI datum
- Create coordinate transformations from WKT, not PROJ strings

* Fri Oct 02 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.10.2-1.fmi
- Rebuilt against macgyver 26.10.2 where Fmi::Cache::Cache uses CLOCK eviction instead of LRU.
  CLOCK is faster than LRU since a cache hit only takes a shared lock (ABI change)

* Sat Sep 26 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.9.26-1.fmi
- Added Fmi::TimeZoneFinder for exact coordinate to timezone resolution from timezone-boundary-builder polygons

* Wed Sep 23 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.9.23-1.fmi
- Use std::shared_lock instead of boost::shared_lock for speed

* Wed Sep 16 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.9.16-1.fmi
- Repackaged due to Fmi::Cache::Cache locking changes

* Mon Aug 10 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.8.10-1.fmi
- PostGIS::read() no longer reports a failed read as an empty result set. OGR signals read failures through the CPL error stack rather than the return value, so a cursor that dies mid-FETCH -- a lost connection, a cancelled query, or a WHERE clause the server rejects, which SetAttributeFilter() accepts because OGR parses the expression itself -- simply made GetNextFeature() return nullptr, indistinguishable from a clean end of data. Both read() overloads now check the error state after the fetch loop and throw. Per-feature reprojection failures are excluded from that check (the state is reset before each fetch) and counted instead, so dropping a feature that falls outside the target projection stays normal while losing every feature, which means the transformation itself is unusable, throws. Also fixed a null dereference in the Features overload, where a feature whose reprojection failed was passed to assignSpatialReference().
* Tue Jul 28 2026 Andris Pavēnis <andris.pavenis@fmi.fi> - 26.7.28-1.fmi
- Extended the 26.7.27 coordinate-system data race fix to cover the remaining unguarded path. That release serialized only the property derivation in SpatialReference::init(), behind a mutex private to that file. Two gaps remained: OGRCreateCoordinateTransformation() ran on the shared cached OGRSpatialReference objects with no lock at all, and the parse mutex in OGRSpatialReferenceFactory was a different mutex, so the guarded paths did not exclude each other either. A thread deriving properties for a CRS could therefore run concurrently with another thread rebuilding that same object's internal PROJ/WKT state via transformation creation, which corrupted the heap and crashed the server later in unrelated allocations. All three GDAL/PROJ entry points touching these shared objects (make_crs, SpatialReference::init, OGRCreateCoordinateTransformation) now share one OGRSpatialReferenceFactory::mutex(). Cold-cache paths only; warm lookups stay lock-free. Added OGRCoordinateTransformationFactoryTest::concurrent_create_is_threadsafe, which aborts within a second against the unfixed library.
* Mon Jul 27 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.7.27-1.fmi
- Fixed a data race when several threads first use the same coordinate system. SpatialReference derives its cached properties from the OGRSpatialReference shared by all threads via OGRSpatialReferenceFactory, but several of the GDAL accessors used are not the pure reads their const signatures suggest: GetRoot() builds the WKT node tree on demand, and EPSGTreatsAsLatLong() swaps the underlying PJ* out and back on every call for a BoundCRS (any +towgs84 or +nadgrids definition, which covers most of the known_datums table). Concurrent cold misses therefore corrupted the heap and could emit bogus 'proj_as_wkt: missing required input' errors. The derivation is now serialized behind a mutex, on the cold-miss path only. getEPSG() additionally no longer walks the shared node tree on every call: the code is resolved once during initialization and cached alongside the other properties.
* Wed Jul 16 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.7.16-1.fmi
- Replaced std::exp in the Gaussian/Taubin smoothing weight with a constexpr lookup table. The kernel depends only on the normalized distance t=dist/radius in [0,1), so exp(-t*t/4.5) can be tabulated once; this removes a per-vertex std::exp from the hot smoothing loop, which is markedly slower on RHEL8 (glibc 2.28). Table error is <1e-6, immaterial for a smoothing approximation.
* Tue Jul 14 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.7.14-1.fmi
- Fixed a PROJ/SQLite deadlock caused by repeated coordinate-system parsing. The OGRSpatialReferenceFactory cache was default-constructed with size 0 and thus stored nothing, so every Create() re-parsed the definition (proj_create_from_wkt -> proj.db) and worker threads could deadlock on PROJ's SQLite mutex. Enabled the cache with a default size of 1000, and serialized cold-miss parses behind a single mutex so no two SetFromUserInput calls run concurrently.

* Thu Jun 25 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.6.25-1.fmi
- Reverted the polyclip/polycut box-wrap guard (26.6.22). Its alternation pre-check classified clipped arc endpoints as entry/exit by array position and treated any non-alternation as a box-wrap, falling back to a lossy reconnection. That mis-fired on valid clipped geometry (boundary-tangent cap arcs, single-point tangencies at limited-area data edges, and polygons with holes), dropping/leaking regions in WMS isoband and map output. Box-wrap protection for self-intersecting input will be redesigned separately.

* Mon Jun 15 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.6.15-1.fmi
- Repackaged to resolve ABI issues

* Mon Jun  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.6.8-1.fmi
- GeometrySmoother: added Taubin lambda|mu smoothing, which alternates a shrinking and an inflating pass so feature sizes (areas) are preserved instead of collapsing, reducing self-intersections from thin features shrinking onto themselves

* Thu May 21 2026 Andris Pavēnis <andris.pavenis@fmi.fi> 26.5.21-1.fmi
- Build also static library

* Sat May  9 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.9-3.fmi
- Fmi::OGR::compactness: add a scalar (area, perimeter) overload alongside the OGRPolygon one. Useful for callers that aggregate per-polygon area / perimeter outside any OGR object — typically because the source format stores polygons as bin-local segments and the perimeter has to be summed across bins (e.g. the gshhg-gmt-nc4 binned NetCDF reader in qdless). Returns 0 for non-positive inputs; both arguments must be in matching units, the result is dimensionless. Lets the qdless lake-roundness filter call into one canonical 4πA/L² implementation instead of inlining the formula.

* Sat May  9 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.9-2.fmi
- Add Fmi::OGR::compactness and Fmi::OGR::filterByCompactness — a generic isoperimetric-compactness (4πA/L²) helper and polygon-collection filter that drops "ragged" shapes from any OGRGeometry. Sits next to Fmi::OGR::despeckle: despeckle is the area filter, the new function is the shape filter sibling. CompactnessMode::Exterior measures the outer ring only (typical lake / island shape intuition); CompactnessMode::Net penalises Swiss-cheese polygons by subtracting hole area and adding hole perimeter. For polygons in a geographic CRS (lat/lon) area is computed on the WGS84 sphere and perimeter via great-circle arcs, so a roughly-circular lake at 70°N scores the same as one at the equator instead of being squashed by the lon = 1°·cos(lat) anisotropy of raw lat/lon space; for projected CRS GDAL's planar get_Area / get_Length are used (assumes a metric CRS, matching the existing despeckle convention). Multipolygons / geometry collections are walked recursively and non-polygon parts pass through unchanged. Designed so the isoperimetric filter is no longer GSHHS-specific — any OGR pipeline (PostGIS reads, contouring output, GeometryAmalgamator results, projected GeoJSON) can drop ragged polygons in a single call. Adds gis/OGR-compactness.cpp and a regression test covering π/4 for unit squares, ~1.0 for 64-gon circles, near-zero for thin rectangles, latitude-invariance at 60°N, Exterior-vs-Net modes with a hole, multipolygon filtering, null-on-empty results, spatial-reference preservation, non-polygon pass-through and minArea in km².

* Sat May  9 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.9-1.fmi
- Add Fmi::Gshhs::read for the legacy binary GSHHS shoreline format (gshhs*.b), a modern-C++ replacement for the deprecated NFmiGshhsTools in libsmartmet-imagine. Returns OGRMultiPolygon in WGS84 (EPSG:4326) so callers can project / clip with the existing Fmi::OGR utilities. RAII file handle, runtime endian detection from the level field, antimeridian-aware bbox prefilter, header-driven hierarchy filter (maxLevel). Filter Options mirror the qdless lake-roundness vocabulary: minIslandAreaKm2 applies to top-level polygons (continents and islands, level == 1); minLakeAreaKm2 and minLakeRoundness apply to nested polygons (lakes, islands-in-lakes, ponds, level >= 2). Roundness is the isoperimetric compactness 4πA/L² (1.0 for a circle, ~0.785 for a square, near 0 for fractal shorelines like Lake Saimaa) and is intentionally exempted for top-level polygons because real continents are also fractal. The perimeter is computed inline as points are decoded using the same flat-earth formula qdless uses (cos(avgLat) lon scaling, 1° = 111.32 km), so compactness values from the binary reader and any future binned-NetCDF consumer agree. Adds gis/Gshhs.{h,cpp} and a regression test covering empty / corrupt / missing files, bbox / area / level / roundness filters and the islands-exemption invariant.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-10.fmi
- GeometryAmalgamator: add an optional mainlandAmalgamate(bool) flag that, when set together with mainlandArea(), runs each above-threshold mainland polygon through the constrained Delaunay triangulation by itself instead of emitting it unchanged. The single-polygon CDT pass closes concavities — small bays / inlets whose gap triangles all have edges shorter than lengthLimit — producing a visibly more solid coastline that recognisably matches what residents would expect. Pays the per-mainland CDT cost (about 220 ms extra on the gshhg.gshhs_h_l1 Northern-Baltic test) but is still much cheaper than putting the mainland into the global cluster CDT, since there is no clustering or neighbour search. Default false preserves the prior bypass-unchanged behaviour. ABI-additive: new bool field at the end of GeometryAmalgamator, downstream rebuild required.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-9.fmi
- GeometryAmalgamator: add an optional mainlandArea(km^2) bypass — polygons whose individual geographic area is at or above the threshold are excluded from the constrained Delaunay triangulation entirely and emitted unchanged (subject to the same areaLimit() test). On dense archipelago data a few huge polygons can hold the majority of all input vertices (3 polygons hold 62 % of vertices in our gshhg.gshhs_h_l1 Northern-Baltic test), and they cannot benefit from amalgamation since the merged outline with a tiny neighbour is essentially identical to themselves; dropping them shrinks the CDT input dramatically. End-to-end on the same test: 1.58 s -> 0.34 s (about 4.7x). Default 0 disables the filter, preserving prior behaviour. Caveat: amalgamated island outlines may slightly cross into the mainland near the coastline because they are no longer joined to the mainland in the triangulation; visually they abut at the coastline anyway. ABI-additive: new field at the end of GeometryAmalgamator, downstream rebuild required.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-8.fmi
- Vendor ankerl::unordered_dense (single-header MIT-licensed flat hash map / set) under include/ankerl and use it in the hot hash-table paths of GeometryAmalgamator (vertex-dedup VertexMap + boundary-walk next_v multimap) and the vendored CDT-cpp library (EdgeUSet, TriIndUSet, TriIndUMap — every internal hash container in CDTUtils.h, by aliasing CDT::unordered_map / CDT::unordered_set to ankerl). The bucket-based std::unordered_{map,set} containers were the dominant cost in CDT::peelLayer and the per-vertex dedup loop on dense archipelago data — perf-recorded at 10.97 % self-time for unordered_set<CDT::Edge>::find alone. After the swap that drops to 2.66 % (~4x); OGRPoint dedup goes from 5.91 % to 3.78 %. End-to-end on the gshhg.gshhs_h_l1 Northern-Baltic amalgamate test: 2.31 s -> 1.58 s (~30 %). Output is bit-different from the std-hash version (PSNR > 35 dB against the prior reference) because ankerl's ordering is implementation-defined and the boundary-walk emits polygons in cluster-traversal order; no semantic change.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-7.fmi
- PostGIS::read: build the GeometryProjector once outside the per-feature loop instead of letting CoordinateTransformation::transformGeometry(geom, double) construct a fresh one per call. The projector constructor's PROJ-database CRS-equivalence search (osgeo::proj::metadata::Identifier::isEquivalentName + repeated SQLite hits in PROJ's database) was consuming ~44 % of total CPU on a 17k-feature gshhg.gshhs_h_l1 read. After the fix the same baseline test goes from 3.7 s to 0.34 s — about 11x faster — with output unchanged. Both PostGIS::read overloads (full-shape and per-feature with attributes) are fixed.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-6.fmi
- GeometrySimplifier: drop Douglas-Peucker support entirely. The Type::DouglasPeucker enumerator, the simplify_dp helper and perpendicular_distance helper are removed; the closed-ring no-anchor branch and the per-segment branch in LineSimplifier are unconditional Visvalingam-Whyatt now. DP was unfit for production map rendering: its kept-furthest-from-chord rule produces visibly spiky output on natural coastlines, and the synthetic-anchor selection on closed rings without topology preservation is O(n^2) per ring (one ~10k-vertex coastline ring took 30+ seconds in our tests). VW is O(n log n), preserves shape character better, and works for the rare polygonal/man-made cases too. ABI-breaking: the enum value list changed and the enum's underlying type may shift; downstream callers MUST be recompiled and any stored DouglasPeucker references replaced with VisvalingamWhyatt or None.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-5.fmi
- GeometryAmalgamator: replace OGRGeometry::UnaryUnion of accepted-triangle polygons with a direct boundary-walk on the constrained Delaunay triangulation. After classifying triangles into accepted/rejected, the merged region's boundary is implicitly defined as the set of half-edges whose accepted side has either no neighbour, a super-triangle-adjacent neighbour, or a rejected neighbour; walking those half-edges with the accepted triangle on the left produces CCW exterior rings and CW hole rings directly, ready to drop into OGRPolygon. The ring stitch tolerates pinch vertices (multiple outgoing half-edges per vertex) by storing them in a multimap. Hole-to-exterior matching uses a boost::geometry::index::rtree on exterior bounding boxes to skip the point-in-ring test for non-overlapping candidates. Densified midpoints inserted on constraint edges in step 1 are dropped via a collinear-vertex pass on each ring. UnaryUnion was the dominant cost on dense archipelago datasets and the boundary-walk skips it entirely. Combined with prior clustering and minTotalArea: gshhg.gshhs_h_l1 Northern-Baltic amalgamate test goes from ~5 minutes (old monolithic UnaryUnion path) to ~2.3 seconds — over 100x speedup. Output is visually equivalent (PSNR > 35 dB vs the old reference) but bit-different because GEOS UnaryUnion does its own snapping/cleaning that the boundary walk doesn't replicate.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-4.fmi
- GeometryAmalgamator: optional pre-CDT cluster total-area filter via new minTotalArea(km^2) setter. After clustering and before triangulating, each cluster's total geographic area in km^2 is computed (Green's theorem on the sphere when the SR is geographic, planar otherwise) and clusters whose total falls below the threshold are dropped. The cluster's total area is an upper bound on the merged-polygon area it could ever produce, so a cluster smaller than a downstream km^2 minarea filter cannot contribute anything that would survive that filter. Sized as ABI-additive (extra double member on GeometryAmalgamator); callers compiled against the previous header MUST be recompiled. Wired into the gis engine to use the same value as MapOptions.minarea so the savings are automatic for WMS.

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-3.fmi
- GeometryAmalgamator: cluster the input polygons into spatially-disjoint connected components before triangulating. The previous implementation built one global constrained Delaunay triangulation over every input polygon and then ran a single OGRGeometry::UnaryUnion across all accepted triangles, both of which scale super-linearly with the input size and got pathologically slow on dense archipelago datasets (gshhg.gshhs_h_l1 in the Northern Baltic at amalgamation_length<=0.015 — 17k input polygons — never completed in 10 minutes). Now flattens the input to individual OGRPolygon* with cached OGREnvelope, builds a boost::geometry::index::rtree of envelopes, runs union-find with the rtree for nearest-neighbour queries (envelopes expanded by lengthLimit), groups polygons by connected component, and runs the existing extract → CDT → classify → UnaryUnion → decompose pipeline once per cluster. Singletons short-circuit the CDT entirely. Same output as before; no API change; hash_value() unchanged so caches stay valid. Wins are largest when clusters are well-separated (every singleton skips the CDT) and present-but-modest when the archipelago is densely interconnected (one large cluster still takes most of the time).

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-2.fmi
- GeometrySimplifier: added active() accessor so callers can check whether the simplifier will actually do any work (mirrors the early-return condition inside apply()).

* Fri May  8 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.5.8-1.fmi
- GeometrySmoother: preserve closure of closed OGRLineStrings — apply_filter for OGRLineString iterates 0..n-2 and writes n-1 smoothed vertices, then called out->closeRings() to re-establish closure, but closeRings() on OGRLineString is a no-op (only polygon-related types implement it), so the output ended up open; downstream code that relies on first==last (e.g. the bezier fitter's closed-ring detection in smartmet-plugin-wms) then mistreated the polyline as open and emitted visibly cut/kinked isolines near the loop's start/end vertex.  Fix by explicitly appending a copy of the first smoothed vertex when the input was closed.
- Documentation: cross-reference the cubic Bezier fitter that currently lives in smartmet-plugin-wms; credit Raph Levien's kurbo library (Apache-2.0/MIT) and his 2009 UC Berkeley PhD thesis "From Spiral to Spline: Optimal Techniques in Interactive Curve Design".

* Mon Apr 13 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.4.13-1.fmi
- Repackaged due to base library API changes

* Mon Mar 30 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.3.30-1.fmi
- Fast code path for WGS84 to WGS84 coordinate transformations

* Thu Mar 26 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.3.26-2.fmi
- GeometryProjector and geometry clipper rewrite

* Fri Mar 20 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> - 26.3.20-1.fmi
- GeometryProjector fixes

* Tue Feb 17 2026 Mika Heiskanen <mika.heiskanen@fmi.fi> 26.2.17-1.fmi
- GeometryProjector fixes

* Thu Feb  5 2026 Andris Pavēnis <andris.pavenis@fmi.fi> 26.2.5-1.fmi
- Update to proj-9.7, gdal-3.12, fmt-12

* Mon Dec 29 2025 Mika Heiskanen <mika.heiskanen@fmi.fi> 25.12.29-1.fmi
- Silenced many compiler warnings

* Tue Dec  2 2025 Andris Pavēnis <andris.pavenis@fmi.fi> 25.12.2-1.fmi
- gdal-3.12 compatibility fix and some additional diagnostic info

* Mon Sep 15 2025 Mika Heiskanen <mika.heiskanen@fmi.fi> - 25.9.15-2.fmi
- Improved OGR methods to handle Z/M values
- Use OGR reversePoints method instead of deprecated reverseWindingOrder

* Thu Jul 24 2025 Mika Heiskanen <mika.heiskanen@fmi.fi> - 25.7.24-1.fmi
- Fixed isses in handling global data wraparounds which caused topology errors.
- Use reversePoints instead of deprecated reverseWindingOrder

* Wed Jun 25 2025 Mika Heiskanen <mika.heiskanen@fmi.fi> - 25.6.25-1.fmi
- Disallow too high precision in SVG output

* Thu Jun 19 2025 Andris Pavēnis <andris.pavenis@fmi.fi> 25.6.19-1.fmi
- Add support for RHEL 10 and RockyLinux 10

* Tue Feb 18 2025 Andris Pavēnis <andris.pavenis@fmi.fi> 25.2.18-1.fmi
- Update to gdal-3.10, geos-3.13 and proj-9.5

* Tue Nov 12 2024 Mika Heiskanen <mika.heiskanen@fmi.fi> - 24.11.12-1.fmi
- Added SpatialReference::WKT() method to avoid repeated exportToWkt() calls
- Changed SpatialReference::hashValue() to use the WKT instead of the less reliable PROJ string

* Wed Aug  7 2024 Andris Pavēnis <andris.pavenis@fmi.fi> 24.8.7-1.fmi
- Update to gdal-3.8, geos-3.12, proj-94 and fmt-11

* Fri Jul 12 2024 Andris Pavēnis <andris.pavenis@fmi.fi> 24.7.12-1.fmi
- Replace many boost library types with C++ standard library ones

* Mon May 27 2024 Andris Pavēnis <andris.pavenis@fmi.fi> 24.5.27-1.fmi
- Repackage due to smartmet-library-macgyver changes

* Wed Apr 24 2024 Mika Heiskanen <mika.heiskanen@fmi.fi> - 24.4.24-1.fmi
- Added GeometrySmoother

* Mon Mar 25 2024 Mika Heiskanen <mika.heiskanen@fmi.fi> - 24.3.25-1.fmi
- Fixed potential nullptr dereference

* Wed Jan  3 2024 Mika Heiskanen <mika.heiskanen@fmi.fi> - 24.1.3-1.fmi
- Added Box::areaFactor for doing px^2 to km^2 conversions

* Tue Nov 21 2023 Mika Heiskanen <mika.heiskanen@fmi.fi> - 23.11.21-1.fmi
- Repackaged since MappedFile ABI changed

* Tue Sep 12 2023 Andris Pavēnis <andris.pavenis@fmi.fi> 23.9.12-1.fmi
- Remove unnecessary dependency on PostGIS package

* Wed Aug 30 2023 Mika Heiskanen <mika.heiskanen@fmi.fi> - 23.8.30-2.fmi
- Added nullptr checks into getEPSG to avoid crashes for unorthodox spatial references

* Wed Aug 30 2023 Mika Heiskanen <mika.heiskanen@fmi.fi> - 23.8.30-1.fmi
- Fixed getEPSG to be more accurate and not to return GEOGCS EPSG for a PROJCS

* Mon Aug 28 2023 Mika Heiskanen <mika.heiskanen@fmi.fi> - 23.8.28-2.fmi
- Added sqlite3pp-devel build dependency

* Mon Aug 28 2023 Mika Heiskanen <mika.heiskanen@fmi.fi> - 23.8.28-1.fmi
- Added SpatialReference::getEPSG
- Added EPSGInfo for retrieving EPSG information from PROJ library database
- Moved BBox from GIS-engine 
- Fixed caches containing GDAL/OGR objects to use a private singleton to ensure correct destruction order

* Mon Aug 21 2023 Andris Pavēnis <andris.pavenis@fmi.fi> 23.8.21-1.fmi
- SrtmTile: use Fmi::MappedFile

* Fri Aug  4 2023 Andris Pavēnis <andris.pavenis@fmi.fi> 23.8.4-1.fmi
- Fix memory leaks

* Fri Jul 28 2023 Andris Pavēnis <andris.pavenis@fmi.fi> 23.7.28-1.fmi
- Repackage due to bulk ABI changes in macgyver/newbase/spine

* Mon Jul 10 2023 Andris Pavēnis <andris.pavenis@fmi.fi> 23.7.10-1.fmi
- Use postgresql 15, gdal 3.5, geos 3.11 and proj-9.0

* Wed Jun  7 2023 Mika Heiskanen <mika.heiskanen@fmi.fi> - 23.6.7-1.fmi
- Faster access to DEM/landcover data by using the Double Checked Locking pattern

* Tue Mar 14 2023 Andris Pavēnis <andris.pavenis@fmi.fi> 23.3.14-2.fmi
- Fix more memory leaks

* Tue Mar 14 2023 Andris Pavēnis <andris.pavenis@fmi.fi> 23.3.14-1.fmi
- Fix memory leaks

* Thu Jan  5 2023 Mika Heiskanen <mika.heiskanen@fmi.fi> - 23.1.5-1.fmi
- Added ProjInfo::erase for removing projection settings

* Wed Dec 21 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.12.21-1.fmi
- Fixed issues discovered by CodeChecker

* Wed Dec 14 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.12.14-1.fmi
- Fixed PROJ parser to allow south/west/east/north suffixes

* Wed Sep 28 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.9.28-1.fmi
- Fixed inverse proj string for ob_tran projections

* Thu Sep  1 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.9.1-2.fmi
- PROJ 7.2 has a potential segfault issue in projection destructors, disabled some explicit calls

* Thu Sep  1 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.9.1-1.fmi
- Avoid valgrind memory leak reports by destructing globals properly

* Wed Jul 27 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.7.27-1.fmi
- Repackaged since macgyver CacheStats ABI changed

* Thu Jun 16 2022 Andris Pavēnis <andris.pavenis@fmi.fi> 22.6.16-1.fmi
- Add support of HEL9, upgrade to libpqxx-7.7.0 (rhel8+) and fmt-8.1.1

* Tue Jun  7 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.6.7-1.fmi
- Fixed nsper circle cut angle

* Wed Jun  1 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.6.1-1.fmi
- Added OGR::exportToSimpleWkt for spatial references

* Wed May  4 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.5.4-1.fmi
- Fixed BoolMatrix bbox calculation to handle ends of rows correctly
- Do not use std::vector<bool> for much better speed
- Fixes to clipping/cutting geometries with a shape
- Added BoolMatrix::hashValue for caching purposes

* Wed Apr  6 2022 Mika Heiskanen <mika.heiskanen@fmi.fi> - 22.4.6-1.fmi
- Bug fix to clipping polygons with holes touching the exterior

* Mon Jan 24 2022 Andris Pavēnis <andris.pavenis@fmi.fi> 22.1.24-1.fmi
- Obsolete postgis31_13 to avoid conflict with required postgis32_13

* Fri Jan 21 2022 Andris Pavēnis <andris.pavenis@fmi.fi> 22.1.21-1.fmi
- Repackage due to upgrade of packages from PGDG repo: gdal-3.4, geos-3.10, proj-8.2

* Tue Dec  7 2021 Andris Pavēnis <andris.pavenis@fmi.fi> 21.12.7-1.fmi
- Update to postgresql 13 and gdal 3.3

* Fri Sep 24 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.9.24-1.fmi
- Fixed OGR::exportToSvg to properly handle failures and trailing zeros

* Mon Sep 13 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.9.13-2.fmi
- Repackaged due to Fmi::Cache statistics fixes

* Mon Sep 13 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.9.13-1.fmi
- Avoid exceptions in ProjInfo parser

* Thu Sep  2 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.9.2-1.fmi
- Small improvement to error messages

* Mon Aug 30 2021 Anssi Reponen <anssi.reponen@fmi.fi> - 21.8.30-1.fmi
- Cache counters added (BRAINSTORM-1005)

* Tue Aug  3 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.8.3-1.fmi
- Preserve +type setting when parsing PROJ strings

* Tue Jul 27 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.7.27-1.fmi
- Silenced several CodeChecker warnings

* Fri Jun 18 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.6.18-1.fmi
- Fixed reconnectLines bug causing a segfault

* Wed Jun 16 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.6.16-1.fmi
- Use Fmi::Exception

* Mon Jun  7 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.6.7-1.fmi
- Fixed possible reference to freed memory

* Mon May 24 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.5.24-1.fmi
- Disabled incorrect tmerc interrupt geometry

* Thu May 20 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.5.20-3.fmi
- Fixed to shape clipping algorithm

* Thu May 20 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.5.20-2.fmi
- Repackaged with improved hashing functions

* Thu May 20 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.5.20-1.fmi
- Use Fmi hash functions, boost::combine_hash produces too many collisions

* Wed May  5 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.5.5-1.fmi
- Fixed several projection interrupts

* Mon May  3 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.5.4-1.fmi
- Added circle clipping code, refactored common parts with rectangle clipping

* Tue Apr 13 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.4.13-1.fmi
- Fixed clipping of very narrow spikes just barely visiting the box

* Mon Mar 29 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.3.29-1.fmi
- Fixed CoordinateTransformation::getTargetCS and getSourceCS not to create temporaries

* Tue Mar 23 2021 Andris Pavenis <andris.pavenis@fmi.fi> - 21.3.23-1.fmi
- Remove explicit RPM dependency on proj72
- Add missing dependencies for devel package

* Fri Feb 26 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.26-1.fmi
- CoordinateTransformation now returns SpatialReference instead of OGRSpatialReference
- SpatialReference now caches EPSGTreatsAsLatlong on construction

* Thu Feb 25 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.25-1.fmi
- Added interrupt of igh_o projection (ocean oriented interrupted Goode homolosine)

* Wed Feb 24 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.24-4.fmi
- Added an interrupt of the central meridian for general oblique transformations. Not sufficient when lon_0 is not zero.

* Wed Feb 24 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.24-3.fmi
- Fixed o_wrap to lon_wrap in projection interrupt generation

* Wed Feb 24 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.24-2.fmi
- Fixed rounding issues in exportToSvg

* Wed Feb 24 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.24-1.fmi
- Fixed polyclip to handle a special case encountered in HIRLAM data

* Sat Feb 20 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.20-1.fmi
- Fixed lon_wrap handling in projection interrupt generation

* Thu Feb 11 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.11-1.fmi
- Always use std::shared_ptr for OGRGeometryPtr

* Wed Feb 10 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.10-1.fmi
- Initialize SpatialReference IsGeographic and IsAxisSwapped booleans on construction for thread safety
- Added SpatialiteReference construction from a shared pointer to OGRSpatialReference to simplify external code

* Mon Feb  1 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.2.1-1.fmi
- Strip lon_0 when extracting the ellipsoid for projections
- Updated definition of WGS84 to use +datum=WGS84 or tests fail with PROJ 7.9

* Fri Jan 22 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.1.22-1.fmi
- Fixed PostGIS to handle the new OFTInteger64 type

* Thu Jan 14 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.1.14-1.fmi
- Repackaged smartmet to resolve debuginfo issues

* Tue Jan 12 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.1.12-1.fmi
- Removed obsolete proj-epsg dependency

* Thu Jan  7 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.1.7-1.fmi
- Fixed OGR::gridNorth based on the WGS84 branch version

* Tue Jan  5 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.1.5-2.fmi
- Do not show password in stack trace on failure to connect to database

* Tue Jan  5 2021 Mika Heiskanen <mika.heiskanen@fmi.fi> - 21.1.5-1.fmi
- Upgrade to fmt 7.1.3

* Mon Jan  4 2021 Andris Pavenis <andris.pavenis@fmi.fi> - 21.1.4-1.fmi
- Rebuild due to PGDG repository change: gdal-3.2 uses geos-3.9 instead of geos-3.8

* Thu Dec 31 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.12.31-1.fmi
- Require devtoolset-7-gcc-c++ to be able to use clang++ -std=c++17
- Upgraded gdal/geos/proj dependencies

* Tue Dec 15 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.12.15-2.fmi
- Upgrade to pgsg12

* Tue Dec 15 2020 Andris Pavenis <andris.pavenis@fmi.fi> - 20.12.15-1.fmi
- Require exactly same version in binary and devel RPM
- proj-epsg tilalle EPEL 8 on proj: use it in case of RHEL 8

* Thu Dec 10 2020 Andris Pavenis <andris.pavenis@fmi.fi> - 20.12.10-1.fmi
- Adapt to makefile.inc changes

* Wed Oct 28 2020 Andris Pavenis <andris.pavenis@fmi.fi> - 20.10.28-1.fmi
- Rebuild due to fmt upgrade

* Mon Oct  5 2020 Andris Pavenis <andris.pavenis@fmi.fi> - 20.10.5-1.fmi
- Rebuild due to smartmet-library-macgyver makefile.inc changes

* Fri Oct  2 2020 Andris Pavenis <andris.pavenis@fmi.fi> - 20.10.2-1.fmi
- Build update (use makefile.inc from smartmet-library-macgyver)
- Revert change to link always with GCC (no more needed)

* Fri Aug 21 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.8.21-1.fmi
- Upgrade to fmt 6.2

* Thu Aug 20 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.8.20-1.fmi
- Optimized exportToSvg to minimize string allocations

* Wed Aug 12 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.8.12-1.fmi
- Added OGRSpatialReferenceFactory
- Added OGRCoordinateTransformationFactory

* Sat Apr 18 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.4.18-1.fmi
- Removed macgyver dependency
- Upgrade to Boost 1.69

* Tue Feb 18 2020 Anssi Reponen <anssi.reponen@fmi.fi> - 20.2.18-1.fmi
- Fixed expanding of MULTILINRSTRING geometry (BRAINSTORM-1757)

* Wed Feb  5 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.2.5-1.fmi
- Fixed gridNorth method to work with GDAL versions > 1

* Wed Jan 29 2020 Mika Heiskanen <mika.heiskanen@fmi.fi> - 20.1.29-1.fmi
- Added OGR::transform to scale the geometry to pixel coordinates

* Wed Dec  4 2019 Mika Heiskanen <mika.heiskanen@fmi.fi> - 19.12.4-1.fmi
- Use -fno-omit-frame-pointer for a better profiling and debugging experience
- Fixed dependency to be on gdal-libs instead of gdal

* Thu Sep 26 2019 Mika Heiskanen <mika.heiskanen@fmi.fi> - 19.9.26-1.fmi
- Added support for GDAL 2
- Avoid regex use to avoid locale locks

* Thu Mar 14 2019 Mika Heiskanen <mika.heiskanen@fmi.fi> - 19.3.14-1.fmi
- Added exportToPrettyWkt and exportToProj functions for spatial references

* Tue Mar  5 2019 Mika Heiskanen <mika.heiskanen@fmi.fi> - 19.3.5-1.fmi
- Added explicit dependencies on PROJ.4 since GDAL may not require it

* Thu Feb 21 2019 Mika Heiskanen <mika.heiskanen@fmi.fi> - 19.2.21-1.fmi
- Despeckling now applies to closed linestrings too to help remove small closed pressure curves

* Mon Dec 10 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.12.10-1.fmi
- Fixed polygon clipping to handle sliver polygons whose intersection coordinates are equal
- Fixed polygon clipping to handle more special cases

* Mon Sep 17 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.9.17-1.fmi
- Fixed PostGIS API

* Sun Sep 16 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.9.16-1.fmi
- Silenced several CodeChecker warnings

* Tue Sep 11 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.9.11-1.fmi
- Silenced several CodeChecker warnings

* Wed Aug 15 2018 Anssi Reponen <anssi.reponen@fmi.fi> - 18.8.15-1.fmi
- Added createFromWkt-function for creating OGRGeometry* from WKT-string
- Added some documentation for existing functions

* Thu Aug  2 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.8.2-1.fmi
- Deprecated old OGR exportToSvg API immediately to avoid overload ambiguities

* Wed Aug  1 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.8.1-2.fmi
- Enabled fractional precision when converting OGR geometries to SVG
- Fixed code never to close linestrings even if rounding would close them

* Wed Aug  1 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.8.1-1.fmi
- Use C++11 for-loops instead of BOOST_FOREACH

* Wed Jul 25 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.7.25-1.fmi
- Prefer nullptr over NULL

* Mon Jul 23 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.7.23-1.fmi
- Avoid integer division in float math to avoid CodeChecker warnings

* Sat Apr  7 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.4.7-1.fmi
- Upgrade to boost 1.66

* Fri Apr  6 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.4.6-1.fmi
- Added OGR::gridNorth for calculating true north azimuths for spatial references

* Tue Apr  3 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.4.3-1.fmi
- Use libfmt where possible instead of string streams

* Wed Mar 7 2018 Anssi Reponen <anssi.reponen@fmi.fi> - 18.3.7-1.fmi
- Use UTC timezone when reading data from PostGIS database (BRAINSTORM-1049)

* Thu Feb  8 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.2.8-1.fmi
- Added explicit postgis version dependency to avoid pgdg problems

* Mon Jan 15 2018 Mika Heiskanen <mika.heiskanen@fmi.fi> - 18.1.15-1.fmi
- Updated postgresql dependency to version 9.5

* Wed Nov 22 2017 Mika Heiskanen <mika.heiskanen@fmi.fi> - 17.11.22-1.fmi
- Added OGR::reverseWindingOrder

* Tue Oct 31 2017 Anssi Reponen <anssi.reponen@fmi.fi> - 17.10.31-1.fmi
- boost::posix_time:ptime type added to Attribute's data type list

* Tue Sep 12 2017 Mika Heiskanen <mika.heiskanen@fmi.fi> - 17.9.12-1.fmi
- Added OGR::exportToWkt for OGRSpatialReference

* Sun Aug 27 2017 Mika Heiskanen <mika.heiskanen@fmi.fi> - 17.8.28-1.fmi
- Upgrade to boost 1.65

* Tue Mar 14 2017 Mika Heiskanen <mika.heiskanen@fmi.fi> - 17.3.14-1.fmi
- Switched to using macgyver StringConversion tools

* Wed Jan 18 2017 Mika Heiskanen <mika.heiskanen@fmi.fi> - 17.1.18-1.fmi
- Upgrade from cppformat-library to fmt

* Fri Jan 13 2017 Mika Heiskanen <mika.heiskanen@fmi.fi> - 17.1.13-1.fmi
- Fixed devel-rpm requirements to refer to the changed name of the main rpm

* Tue Dec 20 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.12.20-1.fmi
- Switched to open source naming conventions

* Wed May 25 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.5.25-1.fmi
- Rectangle clipping now works regardless of input winding rules (backport from GEOS)

* Mon May 9 2016 Anssi Reponen <anssi.reponen@fmi.fi> - 16.5.9-1.fmi
- Error handling corrected in expandGeometry-fuction
- Test cases added for expandGeometry-fuction

* Fri May  6 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.5.6-1.fmi
- Rewrote SVG generation to use strings and cppformat instead of string streams

* Wed May  4 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.5.4-1.fmi
- DEM now allows requested maximum resolution to be zero to imply no limits

* Wed Apr 13 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.4.13-1.fmi
- Fixed PostGIS::read to clone the given spatial reference since no lifetime guarantees are known

* Tue Apr 12 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.4.12-1.fmi
- Fixed PostGIS::read to assign the requested spatial reference to the projected output geometry

* Fri Apr  1 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.4.1-1.fmi
- Despeckle geographies using km^2 units instead of degrees^2

* Thu Mar 31 2016 Mika Heiskanen <mika.heiskanen@fmi.fi> - 16.3.31-1.fmi
- Fixed debuginfo packaging

* Thu Nov 26 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.11.26-1.fmi
- API and types used by API redesigned

* Tue Nov 24 2015 Anssi Reponen <anssi.reponen@fmi.fi> - 15.11.24-1.fmi
- Data structure of return value of getShapeWithAttributes-function modified

* Mon Nov 23 2015 Anssi Reponen <anssi.reponen@fmi.fi> - 15.11.23-2.fmi
- getShapeWithAttributes-function added

* Fri Nov 13 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.11.13-1.fmi
- Fixed a bug in rectangle clipping

* Wed Oct 28 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.10.28-1.fmi
- Replaced deprecated number_cast and lexical_cast commands with to_string etc

* Fri Oct 09 2015 Anssi Reponen <anssi.reponen@fmi.fi> - 15.10.9-1.fmi
- Error in polygon clipping corrected (jira:BRAINSTORM-494)

* Tue Sep 22 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.9.22-1.fmi
- Added support for picking a DEM height from suitable resolution data

* Wed May 13 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.5.13-1.fmi
- Keep the original spatial reference when clipping geometries

* Wed Apr 29 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.4.29-1.fmi
- Added LandCover class for obtaining global information on land cover types

* Mon Mar 23 2015 Tuomo Lauri <tuomo.lauri@fmi.fi> - 15.3.23-1.fmi
- DEM-data is now mapped read-only (due to read-only mounts)

* Fri Feb 27 2015 Anssi Reponen <anssi.reponen@fmi.fi> - 15.2.27-3.fmi
- OGRGeometry returned by expandGeometry function is simplified only if it contains more than 1000 points

* Fri Feb 27 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.2.27-2.fmi
- Fixed the dynamic library to be an executable

* Fri Feb 27 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.2.27-1.fmi
- Fixed rounding of the DEM coordinates, added a new test for Alanya

* Thu Feb 26 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.2.26-1.fmi
- Fixed elevation retrieval at longitude 180

* Wed Feb 25 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.2.25-1.fmi
- Added DEM class for obtaining height globally for any coordinate

* Thu Feb 19 2015 Anssi Reponen <anssi.reponen@fmi.fi> - 15.2.19-1.fmi
- Added functions to construct and expand OGRGeometry

* Wed Jan  7 2015 Mika Heiskanen <mika.heiskanen@fmi.fi> - 15.1.7-1.fmi
- Fixed a bug in formatting number 2999.9499999999998 with one decimal

* Thu Aug 28 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.8.28-1.fmi
- Fixed a bug when clipping a hole in a shape surrounding the rectangle

* Wed Aug 20 2014 Tuomo Lauri <tuomo.lauri@fmi.fi> - 14.8.20-1.fmi
- Fixed memory leak, PostGis::read created coordinate transformations which were never destroyed

* Fri Aug 15 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.8.15-1.fmi
- Fixed memory leaks caused by using OGRFree instead of delete

* Fri Aug  8 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.8.8-1.fmi
- PostGIS API now uses an optional for the where clause
- PostGIS API no longer supports simplification at the server side

* Thu Aug  7 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.8.7-3.fmi
- Changed despeckling units from m^2 to km^2

* Thu Aug  7 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.8.7-2.fmi
- Added despeckling of geometries

* Thu Aug  7 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.8.7-1.fmi
- Added optional geometry simplification to the postgis reader

* Fri Jul 25 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.7.25-1.fmi
- Recompiled with the latest GDAL

* Thu Jun 26 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.26-1.fmi
- Fixed OGR::exportToSVG to work properly for integer precision

* Mon Jun 16 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.16-1.fmi
- Added OGR::inside for testing whether a point is inside a geometry

* Thu Jun 12 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.12-1.fmi
- Added Box::itransform to convert pixel coordinates to world coordinates
- Added Box::width and Box::height accessors

* Mon Jun  9 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.9-1.fmi
- Optimized OGR::exportToSvg for speed

* Sat Jun  7 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.7-1.fmi
- Optimized Box::transform for speed

* Fri Jun  6 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.6-3.fmi
- Optimized inner loops of exportToSvg

* Fri Jun  6 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.6-2.fmi
- Fixed bugs in pretty printing SVG paths

* Fri Jun  6 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.6-1.fmi
- Optimized SVG export for speed

* Wed Jun  4 2014 Mika Heiskanen <mika.heiskanen@fmi.fi> - 14.6.4-1.fmi
- First release collects methods from other packages and adds clipping


